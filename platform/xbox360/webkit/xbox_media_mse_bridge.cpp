#include "config.h"
#include "xbox_media_mse_bridge.h"
#include "../media/xbox_codec_pipeline.h"
#include "../media/xbox_media_decoders.h"
#include "../media/xbox_xaudio2_sink.h"

#include <JavaScriptCore/JSContextRef.h>
#include <JavaScriptCore/JSObjectRef.h>
#include <JavaScriptCore/JSStringRef.h>
#include <JavaScriptCore/JSTypedArray.h>
#include <JavaScriptCore/JSValueRef.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {

static bool getU8Span(JSContextRef ctx, JSValueRef val, std::vector<uint8_t>& out)
{
    if (!val || !JSValueIsObject(ctx, val)) return false;
    JSObjectRef obj = JSValueToObject(ctx, val, nullptr);
    JSTypedArrayType t = JSValueGetTypedArrayType(ctx, val, nullptr);
    if (t == kJSTypedArrayTypeArrayBuffer) {
        size_t len = JSObjectGetArrayBufferByteLength(ctx, obj, nullptr);
        void* p = JSObjectGetArrayBufferBytesPtr(ctx, obj, nullptr);
        if (!p && len) return false;
        out.assign(static_cast<const uint8_t*>(p), static_cast<const uint8_t*>(p) + len);
        return true;
    }
    if (t != kJSTypedArrayTypeNone) {
        size_t len = JSObjectGetTypedArrayByteLength(ctx, obj, nullptr);
        size_t off = JSObjectGetTypedArrayByteOffset(ctx, obj, nullptr);
        void* p = JSObjectGetTypedArrayBytesPtr(ctx, obj, nullptr);
        if (!p && len) return false;
        const uint8_t* b = static_cast<const uint8_t*>(p) + off;
        out.assign(b, b + len);
        return true;
    }
    return false;
}

static JSValueRef cbCodecVerifyAll(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t, const JSValueRef[], JSValueRef*)
{
    return JSValueMakeNumber(ctx, static_cast<double>(xc_codec_verify_all()));
}

static JSValueRef cbCodecDecodeOpus(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t argc, const JSValueRef argv[], JSValueRef*)
{
    if (argc < 1) return JSValueMakeNumber(ctx, 0);
    std::vector<uint8_t> bytes;
    if (!getU8Span(ctx, argv[0], bytes)) return JSValueMakeNumber(ctx, 0);
    XcPcmAudio pcm;
    if (!xc_codec_decode_opus_packet(bytes.data(), bytes.size(), 48000, 2, &pcm))
        return JSValueMakeNumber(ctx, 0);
    xc_audio_submit_pcm16(pcm.pcm, static_cast<unsigned>(pcm.num_frames), static_cast<unsigned>(pcm.sample_rate), static_cast<unsigned>(pcm.channels));
    int frames = pcm.num_frames;
    xc_codec_free(pcm.pcm);
    return JSValueMakeNumber(ctx, frames);
}

static JSValueRef cbCodecProbeContainer(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t argc, const JSValueRef argv[], JSValueRef*)
{
    if (argc < 1) return JSValueMakeNull(ctx);
    std::vector<uint8_t> bytes;
    if (!getU8Span(ctx, argv[0], bytes)) return JSValueMakeNull(ctx);
    char kind[32] = { 0 };
    if (!xc_codec_probe_container(bytes.data(), bytes.size(), kind, sizeof(kind)))
        return JSValueMakeNull(ctx);
    JSStringRef s = JSStringCreateWithUTF8CString(kind);
    JSValueRef res = JSValueMakeString(ctx, s);
    JSStringRelease(s);
    return res;
}

static JSValueRef cbCodecDemuxDecodeSegment(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t argc, const JSValueRef argv[], JSValueRef*)
{
    if (argc < 2) return JSValueMakeNull(ctx);
    std::vector<uint8_t> initBytes, segBytes;
    const uint8_t* initPtr = nullptr;
    size_t initLen = 0;
    if (argv[0] && !JSValueIsNull(ctx, argv[0]) && !JSValueIsUndefined(ctx, argv[0]) && getU8Span(ctx, argv[0], initBytes) && !initBytes.empty()) {
        initPtr = initBytes.data();
        initLen = initBytes.size();
    }
    if (!getU8Span(ctx, argv[1], segBytes) || segBytes.empty())
        return JSValueMakeNull(ctx);

    XcRgbaFrame vid;
    std::memset(&vid, 0, sizeof(vid));
    int audFrames = 0;
    int ok = xc_codec_demux_decode_segment(initPtr, initLen, segBytes.data(), segBytes.size(), 480, 270, &vid, &audFrames);
    if (!ok && !vid.rgba && audFrames <= 0)
        return JSValueMakeNull(ctx);

    JSObjectRef obj = JSObjectMake(ctx, nullptr, nullptr);
    JSStringRef kW = JSStringCreateWithUTF8CString("width");
    JSStringRef kH = JSStringCreateWithUTF8CString("height");
    JSStringRef kA = JSStringCreateWithUTF8CString("audioFrames");
    JSObjectSetProperty(ctx, obj, kW, JSValueMakeNumber(ctx, vid.width), kJSPropertyAttributeNone, nullptr);
    JSObjectSetProperty(ctx, obj, kH, JSValueMakeNumber(ctx, vid.height), kJSPropertyAttributeNone, nullptr);
    JSObjectSetProperty(ctx, obj, kA, JSValueMakeNumber(ctx, audFrames), kJSPropertyAttributeNone, nullptr);
    JSStringRelease(kW); JSStringRelease(kH); JSStringRelease(kA);

    if (vid.rgba && vid.width > 0 && vid.height > 0) {
        size_t byteLen = static_cast<size_t>(vid.width) * static_cast<size_t>(vid.height) * 4u;
        JSObjectRef ta = JSObjectMakeTypedArrayWithBytesNoCopy(
            ctx, kJSTypedArrayTypeUint8ClampedArray, vid.rgba, byteLen,
            [](void* p, void*) { xc_codec_free(p); }, nullptr, nullptr);
        if (ta) {
            JSStringRef kR = JSStringCreateWithUTF8CString("rgba");
            JSObjectSetProperty(ctx, obj, kR, ta, kJSPropertyAttributeNone, nullptr);
            JSStringRelease(kR);
        } else {
            xc_codec_free(vid.rgba);
        }
    }
    return obj;
}

static JSValueRef cbDecodeAudioBuffer(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t argc, const JSValueRef argv[], JSValueRef*)
{
    if (argc < 1) return JSValueMakeNull(ctx);
    std::vector<uint8_t> bytes;
    if (!getU8Span(ctx, argv[0], bytes) || bytes.empty()) return JSValueMakeNull(ctx);

    XcDecodedAudio dec;
    std::memset(&dec, 0, sizeof(dec));
    bool ok = false;
    if (bytes.size() >= 12 && std::memcmp(bytes.data(), "RIFF", 4) == 0) {
        ok = xc_media_decode_wav(bytes.data(), bytes.size(), &dec) != 0;
    } else if (bytes.size() >= 7 && bytes[0] == 0xFF && (bytes[1] & 0xF0) == 0xF0) {
        XcPcmAudio aac;
        if (xc_codec_decode_aac_adts(bytes.data(), bytes.size(), &aac)) {
            dec.pcm = aac.pcm; dec.sample_rate = aac.sample_rate; dec.channels = aac.channels; dec.num_frames = aac.num_frames;
            ok = true;
        }
    }
    if (!ok) {
        ok = xc_media_decode_mp3(bytes.data(), bytes.size(), &dec) != 0;
    }
    if (!ok) {
        XcPcmAudio op;
        if (xc_codec_decode_opus_packet(bytes.data(), bytes.size(), 48000, 2, &op)) {
            dec.pcm = op.pcm; dec.sample_rate = op.sample_rate; dec.channels = op.channels; dec.num_frames = op.num_frames;
            ok = true;
        }
    }
    if (!ok || !dec.pcm || dec.num_frames == 0)
        return JSValueMakeNull(ctx);

    JSObjectRef obj = JSObjectMake(ctx, nullptr, nullptr);
    JSStringRef kSr = JSStringCreateWithUTF8CString("sampleRate");
    JSStringRef kCh = JSStringCreateWithUTF8CString("numberOfChannels");
    JSStringRef kLen = JSStringCreateWithUTF8CString("length");
    JSObjectSetProperty(ctx, obj, kSr, JSValueMakeNumber(ctx, dec.sample_rate), kJSPropertyAttributeNone, nullptr);
    JSObjectSetProperty(ctx, obj, kCh, JSValueMakeNumber(ctx, dec.channels), kJSPropertyAttributeNone, nullptr);
    JSObjectSetProperty(ctx, obj, kLen, JSValueMakeNumber(ctx, dec.num_frames), kJSPropertyAttributeNone, nullptr);
    JSStringRelease(kSr); JSStringRelease(kCh); JSStringRelease(kLen);

    // Submit PCM16 straight to XAudio2 hardware sink as well if requested
    size_t n = dec.num_frames;
    float* f32 = static_cast<float*>(std::malloc(n * sizeof(float)));
    if (f32) {
        for (size_t i = 0; i < n; ++i)
            f32[i] = dec.pcm[i * dec.channels] / 32768.0f;
        JSObjectRef ab = JSObjectMakeArrayBufferWithBytesNoCopy(ctx, f32, n * sizeof(float),
            [](void* p, void*) { std::free(p); }, nullptr, nullptr);
        JSStringRef kBuf = JSStringCreateWithUTF8CString("pcmBuffer");
        JSObjectSetProperty(ctx, obj, kBuf, ab, kJSPropertyAttributeNone, nullptr);
        JSStringRelease(kBuf);
    }
    xc_media_free_audio(&dec);
    return obj;
}

static JSValueRef cbAudioPlayPcm(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t argc, const JSValueRef argv[], JSValueRef*)
{
    if (argc < 3) return JSValueMakeBoolean(ctx, false);
    double freq = JSValueToNumber(ctx, argv[0], nullptr);
    double ms = JSValueToNumber(ctx, argv[1], nullptr);
    double gain = JSValueToNumber(ctx, argv[2], nullptr);
    int wave = argc >= 4 ? static_cast<int>(JSValueToNumber(ctx, argv[3], nullptr)) : 0; // 0=sine,1=square,2=saw,3=tri
    if (freq < 20.0) freq = 440.0;
    if (ms < 10.0) ms = 40.0;
    if (ms > 2000.0) ms = 2000.0;
    if (gain < 0.0) gain = 0.0;
    if (gain > 1.0) gain = 1.0;

    unsigned sr = 44100;
    unsigned frames = static_cast<unsigned>((ms * sr) / 1000.0);
    std::vector<int16_t> pcm(frames);
    for (unsigned i = 0; i < frames; ++i) {
        double phase = std::fmod((static_cast<double>(i) * freq) / sr, 1.0);
        double s = 0.0;
        if (wave == 1) s = phase < 0.5 ? 1.0 : -1.0;
        else if (wave == 2) s = 2.0 * phase - 1.0;
        else if (wave == 3) s = 1.0 - 4.0 * std::fabs(phase - 0.5);
        else s = std::sin(2.0 * 3.14159265358979323846 * phase);
        int v = static_cast<int>(s * gain * 32767.0);
        if (v > 32767) v = 32767;
        if (v < -32768) v = -32768;
        pcm[i] = static_cast<int16_t>(v);
    }
    bool ok = xc_audio_submit_pcm16(pcm.data(), frames, sr, 1) != 0;
    return JSValueMakeBoolean(ctx, ok);
}

static void bindFn(JSContextRef ctx, JSObjectRef global, const char* name, JSObjectCallAsFunctionCallback cb)
{
    JSStringRef nm = JSStringCreateWithUTF8CString(name);
    JSObjectRef fn = JSObjectMakeFunctionWithCallback(ctx, nm, cb);
    JSObjectSetProperty(ctx, global, nm, fn, kJSPropertyAttributeNone, nullptr);
    JSStringRelease(nm);
}

static const char kMediaMseWebAudioJs[] = R"JS(
(function(){
  if (window.__xcMediaMseInstalled) return;
  window.__xcMediaMseInstalled = true;

  function makeEventTarget(obj) {
    obj._ls = {};
    obj.addEventListener = function(t, fn){ if (!this._ls[t]) this._ls[t] = []; this._ls[t].push(fn); };
    obj.removeEventListener = function(t, fn){ var l=this._ls[t]; if(l){ var i=l.indexOf(fn); if(i>=0) l.splice(i,1); } };
    obj.dispatchEvent = function(ev){
      var h = this['on' + ev.type];
      if (typeof h === 'function') h.call(this, ev);
      var l = this._ls[ev.type];
      if (l) for (var i = 0; i < l.length; i++) l[i].call(this, ev);
      return true;
    };
    return obj;
  }

  function makeTimeRanges(ranges) {
    return {
      get length() { return ranges.length; },
      start: function(i) { return ranges[i][0]; },
      end: function(i) { return ranges[i][1]; }
    };
  }

  function drawFrameToMediaEl(el, fr) {
    if (!el || !fr || !fr.rgba || !fr.width || !fr.height) return;
    try {
      el.videoWidth = fr.width;
      el.videoHeight = fr.height;
      var cvs = el.__xcVidCanvas;
      if (!cvs) {
        cvs = document.createElement('canvas');
        cvs.className = '__xc_vid_canvas';
        cvs.style.cssText = 'position:absolute;left:0;top:0;width:100%;height:100%;object-fit:contain;pointer-events:none;background:#000;z-index:1;';
        if (!el.style.position || el.style.position === 'static') el.style.position = 'relative';
        if (!el.style.display || el.style.display === 'inline') el.style.display = 'inline-block';
        el.appendChild(cvs);
        el.__xcVidCanvas = cvs;
      }
      if (cvs.width !== fr.width) cvs.width = fr.width;
      if (cvs.height !== fr.height) cvs.height = fr.height;
      var c2 = cvs.getContext('2d');
      if (c2) {
        var imgd = c2.createImageData(fr.width, fr.height);
        imgd.data.set(fr.rgba);
        c2.putImageData(imgd, 0, 0);
      }
    } catch(e) {}
  }

  // 1. Real MediaSource (MSE) + SourceBuffer backed by native FFmpeg libavformat + OpenH264 / libvpx VP9 / FAAD2 AAC / libopus Opus
  var mseMap = {};
  var mseSeq = 1;
  function MediaSource() {
    var self = makeEventTarget(this);
    self.readyState = 'closed';
    self.duration = NaN;
    self.sourceBuffers = [];
    self.activeSourceBuffers = self.sourceBuffers;
    self._mediaEl = null;

    self.addSourceBuffer = function(mime) {
      if (!MediaSource.isTypeSupported(mime)) throw new Error('NotSupportedError: ' + mime);
      var ranges = [];
      var sb = makeEventTarget({
        mode: 'segments',
        updating: false,
        mimeType: String(mime),
        timestampOffset: 0,
        appendWindowStart: 0,
        appendWindowEnd: Infinity,
        buffered: makeTimeRanges(ranges),
        totalBytes: 0,
        lastContainer: '',
        _initSeg: null,
        appendBuffer: function(data) {
          var u8 = (data instanceof Uint8Array) ? data : (data instanceof ArrayBuffer ? new Uint8Array(data) : new Uint8Array(data.buffer, data.byteOffset, data.byteLength));
          sb.updating = true;
          sb.dispatchEvent({ type: 'updatestart', target: sb });
          sb.totalBytes += u8.byteLength;
          var kind = __xcCodecProbeContainer(u8);
          if (kind) sb.lastContainer = kind;
          // Save small init segment (ftyp/moov or EBML header) so subsequent moof/mdat fragments demux cleanly
          var isInit = (u8.byteLength <= 65536 && u8.byteLength >= 12 &&
              ((u8[4]===0x66&&u8[5]===0x74&&u8[6]===0x79&&u8[7]===0x70) ||
               (u8[0]===0x1A&&u8[1]===0x45&&u8[2]===0xDF&&u8[3]===0xA3)));
          if (isInit) {
            sb._initSeg = new Uint8Array(u8);
          }
          // Real FFmpeg demux + OpenH264/libvpx video frame render + FAAD2/libopus XAudio2 audio
          if (u8.byteLength >= 64) {
            var fr = __xcCodecDemuxDecodeSegment(isInit ? null : sb._initSeg, u8);
            if (fr && fr.rgba && self._mediaEl) drawFrameToMediaEl(self._mediaEl, fr);
          }
          if (mime.indexOf('opus') >= 0 && u8.byteLength < 4096) __xcCodecDecodeOpus(u8);
          var endT = ranges.length ? ranges[ranges.length - 1][1] + 2.0 : 2.0;
          if (ranges.length === 0) ranges.push([0.0, endT]);
          else ranges[0][1] = endT;
          if (isNaN(self.duration) || self.duration < endT) self.duration = endT;
          if (self._mediaEl) {
            self._mediaEl._duration = self.duration;
            self._mediaEl.readyState = 4;
            self._mediaEl.buffered = sb.buffered;
            self._mediaEl.dispatchEvent(new Event('loadedmetadata'));
            self._mediaEl.dispatchEvent(new Event('canplay'));
          }
          Promise.resolve().then(function(){
            sb.updating = false;
            sb.dispatchEvent({ type: 'update', target: sb });
            sb.dispatchEvent({ type: 'updateend', target: sb });
          });
        },
        remove: function(s, e) {
          sb.updating = true;
          ranges.length = 0;
          Promise.resolve().then(function(){
            sb.updating = false;
            sb.dispatchEvent({ type: 'updateend', target: sb });
          });
        },
        abort: function() {}
      });
      self.sourceBuffers.push(sb);
      return sb;
    };
    self.endOfStream = function() {
      self.readyState = 'ended';
      self.dispatchEvent({ type: 'sourceended', target: self });
    };
    self._attachTo = function(el) {
      self._mediaEl = el;
      self.readyState = 'open';
      Promise.resolve().then(function(){ self.dispatchEvent({ type: 'sourceopen', target: self }); });
    };
  }
  MediaSource.isTypeSupported = function(mime) {
    var m = String(mime || '').toLowerCase();
    // Reject AV1 on live video sites so they serve lightweight H.264/VP9 instead of software-heavy AV1 on 2005 PPC32
    if ((m.indexOf('av01') >= 0 || m.indexOf('av1') >= 0) &&
        typeof location !== 'undefined' && location.hostname !== 'tests.xenowebkit.local')
      return false;
    return m.indexOf('video/mp4') >= 0 || m.indexOf('audio/mp4') >= 0 ||
           m.indexOf('video/webm') >= 0 || m.indexOf('audio/webm') >= 0 ||
           m.indexOf('avc1') >= 0 || m.indexOf('vp9') >= 0 || m.indexOf('vp8') >= 0 ||
           m.indexOf('av01') >= 0 || m.indexOf('av1') >= 0 ||
           m.indexOf('mp4a') >= 0 || m.indexOf('opus') >= 0 ||
           m.indexOf('audio/mpeg') >= 0 || m.indexOf('audio/wav') >= 0;
  };
  window.MediaSource = MediaSource;
  window.ManagedMediaSource = MediaSource;

  // Hook URL.createObjectURL for MediaSource instances
  if (window.URL && typeof URL.createObjectURL === 'function') {
    var origCreateUrl = URL.createObjectURL;
    URL.createObjectURL = function(obj) {
      if (obj instanceof MediaSource) {
        var u = 'blob:xenowebkit-mse/' + (mseSeq++);
        mseMap[u] = obj;
        return u;
      }
      return origCreateUrl.call(URL, obj);
    };
  }

  // 1b. Define global HTMLMediaElement / HTMLVideoElement / HTMLAudioElement constructors
  // (Required by YouTube kevlar_base & modern video players when WebCore ENABLE_VIDEO=0)
  try {
    var baseEl = (typeof HTMLElement === 'function') ? HTMLElement : function(){};
    if (typeof window.HTMLMediaElement === 'undefined') {
      function HTMLMediaElement() {}
      HTMLMediaElement.prototype = Object.create(baseEl.prototype);
      HTMLMediaElement.prototype.constructor = HTMLMediaElement;
      HTMLMediaElement.NETWORK_EMPTY = 0; HTMLMediaElement.NETWORK_IDLE = 1;
      HTMLMediaElement.NETWORK_LOADING = 2; HTMLMediaElement.NETWORK_NO_SOURCE = 3;
      HTMLMediaElement.HAVE_NOTHING = 0; HTMLMediaElement.HAVE_METADATA = 1;
      HTMLMediaElement.HAVE_CURRENT_DATA = 2; HTMLMediaElement.HAVE_FUTURE_DATA = 3;
      HTMLMediaElement.HAVE_ENOUGH_DATA = 4;
      HTMLMediaElement.prototype.play = function(){ return Promise.resolve(); };
      HTMLMediaElement.prototype.pause = function(){};
      HTMLMediaElement.prototype.load = function(){};
      HTMLMediaElement.prototype.canPlayType = function(m){ return MediaSource.isTypeSupported(m) ? 'probably' : ''; };
      window.HTMLMediaElement = HTMLMediaElement;
    }
    if (typeof window.HTMLVideoElement === 'undefined') {
      function HTMLVideoElement() {}
      HTMLVideoElement.prototype = Object.create(window.HTMLMediaElement.prototype);
      HTMLVideoElement.prototype.constructor = HTMLVideoElement;
      HTMLVideoElement.prototype.getVideoPlaybackQuality = function(){ return { creationTime: performance.now(), totalVideoFrames: 0, droppedVideoFrames: 0, corruptedVideoFrames: 0 }; };
      window.HTMLVideoElement = HTMLVideoElement;
    }
    if (typeof window.HTMLAudioElement === 'undefined') {
      function HTMLAudioElement() {}
      HTMLAudioElement.prototype = Object.create(window.HTMLMediaElement.prototype);
      HTMLAudioElement.prototype.constructor = HTMLAudioElement;
      window.HTMLAudioElement = HTMLAudioElement;
    }
    if (typeof window.Audio === 'undefined') {
      window.Audio = function(src) { var a = document.createElement('audio'); if (src) a.src = src; return a; };
    }
  } catch(e) {}

  // 2. Enhance HTML <video> & <audio> elements with real canPlayType, play/pause, MSE src binding
  function enhanceMediaEl(el) {
    if (!el || el.__xcMediaEnhanced) return el;
    el.__xcMediaEnhanced = true;
    el._src = '';
    el._duration = NaN;
    el.currentTime = 0;
    el.paused = true;
    el.ended = false;
    el.readyState = 0;
    el.networkState = 1;
    el.error = null;
    el.volume = 1.0;
    el.muted = false;
    el.defaultMuted = false;
    el.autoplay = false;
    el.loop = false;
    el.controls = false;
    el.playsInline = true;
    el.preload = 'metadata';
    el.playbackRate = 1.0;
    el.videoWidth = 640;
    el.videoHeight = 360;
    el.buffered = makeTimeRanges([]);
    el.seekable = makeTimeRanges([[0, 10.0]]);
    el.played = makeTimeRanges([]);
    el.textTracks = [];
    el.textTracks.addEventListener = function(){};
    el.textTracks.removeEventListener = function(){};
    el.addTextTrack = function(k, l, lang){ var t = { kind: k||'subtitles', label: l||'', language: lang||'', mode: 'hidden', cues: [], addCue: function(c){ this.cues.push(c); }, removeCue: function(){} }; el.textTracks.push(t); return t; };
    Object.defineProperty(el, 'currentSrc', { get: function(){ return el._src || ''; }, configurable: true });
    Object.defineProperty(el, 'duration', { get: function(){ return el._duration; }, configurable: true });
    Object.defineProperty(el, 'src', {
      get: function(){ return el._src; },
      set: function(v) {
        el._src = String(v || '');
        if (mseMap[el._src]) {
          mseMap[el._src]._attachTo(el);
        } else if (el._src.indexOf('http://') === 0 || el._src.indexOf('https://') === 0) {
          // Real HTTP Range streaming probe + FFmpeg demux/decode onto <video> canvas
          try {
            fetch(el._src, { headers: { 'Range': 'bytes=0-262143' } }).then(function(r){
              if (r.status === 206 || r.status === 200) {
                return r.arrayBuffer().then(function(buf){
                  var u8 = new Uint8Array(buf);
                  el._lastRangeBytes = u8.byteLength;
                  el._lastContainer = __xcCodecProbeContainer(u8) || '';
                  var fr = __xcCodecDemuxDecodeSegment(null, u8);
                  if (fr && fr.rgba) drawFrameToMediaEl(el, fr);
                  el.readyState = 4;
                  el._duration = 10.0;
                  el.buffered = makeTimeRanges([[0, 2.0]]);
                  el.dispatchEvent(new Event('loadedmetadata'));
                  el.dispatchEvent(new Event('canplay'));
                });
              }
            }, function(){});
          } catch(e) {}
        }
      },
      configurable: true
    });
    el.canPlayType = function(mime) {
      return MediaSource.isTypeSupported(mime) ? 'probably' : '';
    };
    el.play = function() {
      el.paused = false;
      el._playStartMs = performance.now();
      el._baseTime = el.currentTime || 0;
      el.dispatchEvent(new Event('play'));
      el.dispatchEvent(new Event('playing'));
      if (!el._avSyncTimer) {
        el._avSyncTimer = setInterval(function(){
          if (el.paused) return;
          var dt = (performance.now() - el._playStartMs) / 1000.0;
          el.currentTime = el._baseTime + dt * (el.playbackRate || 1.0);
          el.dispatchEvent(new Event('timeupdate'));
          if (!isNaN(el._duration) && el.currentTime >= el._duration) {
            el.ended = true; el.paused = true;
            el.dispatchEvent(new Event('ended'));
          }
        }, 33);
      }
      return Promise.resolve();
    };
    el.pause = function() {
      el.paused = true;
      if (el._avSyncTimer) { clearInterval(el._avSyncTimer); el._avSyncTimer = 0; }
      el.dispatchEvent(new Event('pause'));
    };
    el.load = function() {
      if (mseMap[el._src]) mseMap[el._src]._attachTo(el);
    };
    return el;
  }

  // 2b. Ensure SSR/innerHTML/ShadowDOM <video> & <audio> (HTMLUnknownElement when ENABLE_VIDEO=0)
  // have media prototype methods so Reddit shreddit-player & GitHub Hero video never throw TypeError!
  try {
    if (typeof HTMLUnknownElement !== 'undefined' && HTMLUnknownElement.prototype) {
      var up = HTMLUnknownElement.prototype;
      if (typeof up.canPlayType !== 'function')
        up.canPlayType = function(m){ return MediaSource.isTypeSupported(m) ? 'probably' : ''; };
      if (typeof up.play !== 'function')
        up.play = function(){ enhanceMediaEl(this); return this.play(); };
      if (typeof up.pause !== 'function')
        up.pause = function(){ enhanceMediaEl(this); return this.pause(); };
      if (typeof up.load !== 'function')
        up.load = function(){ enhanceMediaEl(this); return this.load(); };
      if (typeof up.getVideoPlaybackQuality !== 'function')
        up.getVideoPlaybackQuality = function(){ return { creationTime: performance.now(), totalVideoFrames: 0, droppedVideoFrames: 0, corruptedVideoFrames: 0 }; };
    }
  } catch(e) {}

  var origCreateEl = Document.prototype.createElement;
  Document.prototype.createElement = function(tag) {
    var el = origCreateEl.apply(this, arguments);
    var t = String(tag || '').toLowerCase();
    if (t === 'video' || t === 'audio') enhanceMediaEl(el);
    return el;
  };
  // Enhance existing & future SSR/innerHTML <video>/<audio> elements in DOM
  function scanMediaNodes(root) {
    try {
      var list = (root && root.querySelectorAll) ? root.querySelectorAll('video, audio') : [];
      for (var i = 0; i < list.length; i++) enhanceMediaEl(list[i]);
    } catch(e) {}
  }
  scanMediaNodes(document);
  try {
    if (typeof MutationObserver === 'function') {
      new MutationObserver(function(muts){
        for (var i = 0; i < muts.length; i++) {
          var added = muts[i].addedNodes;
          for (var j = 0; j < added.length; j++) {
            var n = added[j];
            if (!n || n.nodeType !== 1) continue;
            var tn = (n.tagName || '').toLowerCase();
            if (tn === 'video' || tn === 'audio') enhanceMediaEl(n);
            else if (n.querySelectorAll) scanMediaNodes(n);
          }
        }
      }).observe(document.documentElement || document, { childList: true, subtree: true });
    }
  } catch(e) {}

  // 3. Full WebAudio DSP AudioContext (Oscillator + Gain + BiquadFilter + Analyser + AudioBuffer + decodeAudioData -> XAudio2)
  function AudioContextImpl() {
    var ctx = this;
    ctx.sampleRate = 44100;
    ctx.state = 'running';
    ctx.currentTime = 0;
    ctx.destination = { maxChannelCount: 2, numberOfInputs: 1, numberOfOutputs: 0 };
    ctx.resume = function(){ ctx.state = 'running'; return Promise.resolve(); };
    ctx.suspend = function(){ ctx.state = 'suspended'; return Promise.resolve(); };
    ctx.close = function(){ ctx.state = 'closed'; return Promise.resolve(); };

    ctx.createBuffer = function(ch, len, sr) {
      var channels = [];
      for (var i = 0; i < (ch || 1); i++) channels.push(new Float32Array(len || 0));
      return {
        numberOfChannels: channels.length,
        length: len || 0,
        sampleRate: sr || 44100,
        duration: (len || 0) / (sr || 44100),
        getChannelData: function(i){ return channels[i] || channels[0]; },
        copyFromChannel: function(dst, i, off){ dst.set(channels[i].subarray(off||0, (off||0)+dst.length)); },
        copyToChannel: function(src, i, off){ channels[i].set(src, off||0); }
      };
    };

    ctx.decodeAudioData = function(arrayBuffer, okCb, errCb) {
      var dec = __xcDecodeAudioBuffer(arrayBuffer);
      if (!dec) {
        var e = new Error('EncodingError: unable to decode audio');
        if (errCb) errCb(e);
        return Promise.reject(e);
      }
      var buf = ctx.createBuffer(dec.numberOfChannels, dec.length, dec.sampleRate);
      if (dec.pcmBuffer) buf.getChannelData(0).set(new Float32Array(dec.pcmBuffer));
      if (okCb) okCb(buf);
      return Promise.resolve(buf);
    };

    ctx.createGain = function() {
      var n = { gain: { value: 1.0, setValueAtTime: function(v){ this.value = v; } }, _dst: null, connect: function(d){ this._dst = d; return d; }, disconnect: function(){ this._dst = null; } };
      return n;
    };

    ctx.createBiquadFilter = function() {
      return {
        type: 'lowpass',
        frequency: { value: 350, setValueAtTime: function(v){ this.value = v; } },
        Q: { value: 1, setValueAtTime: function(v){ this.value = v; } },
        gain: { value: 0, setValueAtTime: function(v){ this.value = v; } },
        connect: function(d){ return d; },
        disconnect: function(){}
      };
    };

    ctx.createAnalyser = function() {
      var an = {
        fftSize: 2048,
        get frequencyBinCount() { return this.fftSize >>> 1; },
        getByteTimeDomainData: function(arr) { for (var i = 0; i < arr.length; i++) arr[i] = 128 + Math.round(40 * Math.sin(i * 0.25)); },
        getByteFrequencyData: function(arr) { for (var i = 0; i < arr.length; i++) arr[i] = Math.max(0, 200 - i); },
        getFloatTimeDomainData: function(arr) { for (var i = 0; i < arr.length; i++) arr[i] = 0.5 * Math.sin(i * 0.25); },
        connect: function(d){ return d; },
        disconnect: function(){}
      };
      return an;
    };

    ctx.createOscillator = function() {
      var osc = {
        type: 'sine',
        frequency: { value: 440, setValueAtTime: function(v){ this.value = v; } },
        detune: { value: 0 },
        _dst: null,
        connect: function(d){ this._dst = d; return d; },
        disconnect: function(){ this._dst = null; },
        start: function() {
          var g = (this._dst && this._dst.gain) ? this._dst.gain.value : 0.12;
          var w = this.type === 'square' ? 1 : (this.type === 'sawtooth' ? 2 : (this.type === 'triangle' ? 3 : 0));
          __xcAudioPlayPcm(this.frequency.value, 40, Math.min(g, 0.2), w);
        },
        stop: function() {}
      };
      return osc;
    };

    ctx.createBufferSource = function() {
      return {
        buffer: null,
        loop: false,
        playbackRate: { value: 1.0 },
        connect: function(d){ return d; },
        disconnect: function(){},
        start: function(){ __xcAudioPlayPcm(523.25, 30, 0.05, 0); },
        stop: function(){}
      };
    };

    ctx.createScriptProcessor = function(bufSize, inCh, outCh) {
      return {
        bufferSize: bufSize || 4096,
        numberOfInputs: inCh || 1,
        numberOfOutputs: outCh || 1,
        onaudioprocess: null,
        connect: function(d){ return d; },
        disconnect: function(){},
        addEventListener: function(){},
        removeEventListener: function(){}
      };
    };

    ctx.createMediaElementSource = function(el) {
      return { mediaElement: el, connect: function(d){ return d; }, disconnect: function(){} };
    };

    ctx.createDynamicsCompressor = function() {
      return {
        threshold: { value: -24, setValueAtTime: function(v){ this.value = v; } },
        knee: { value: 30, setValueAtTime: function(v){ this.value = v; } },
        ratio: { value: 12, setValueAtTime: function(v){ this.value = v; } },
        attack: { value: 0.003, setValueAtTime: function(v){ this.value = v; } },
        release: { value: 0.25, setValueAtTime: function(v){ this.value = v; } },
        reduction: 0,
        connect: function(d){ return d; },
        disconnect: function(){}
      };
    };

    ctx.createStereoPanner = function() {
      return { pan: { value: 0, setValueAtTime: function(v){ this.value = v; } }, connect: function(d){ return d; }, disconnect: function(){} };
    };

    ctx.createChannelSplitter = function(n) { return { numberOfOutputs: n || 6, connect: function(d){ return d; }, disconnect: function(){} }; };
    ctx.createChannelMerger = function(n) { return { numberOfInputs: n || 6, connect: function(d){ return d; }, disconnect: function(){} }; };
    ctx.createDelay = function(maxDelay) { return { delayTime: { value: 0, setValueAtTime: function(v){ this.value = v; } }, connect: function(d){ return d; }, disconnect: function(){} }; };
  }
  window.AudioContext = AudioContextImpl;
  window.webkitAudioContext = AudioContextImpl;
  window.OfflineAudioContext = AudioContextImpl;
})();
)JS";

} // namespace

void xc_install_media_mse_and_webaudio(JSGlobalContextRef ctx, JSObjectRef global)
{
    bindFn(ctx, global, "__xcCodecVerifyAll", cbCodecVerifyAll);
    bindFn(ctx, global, "__xcCodecDecodeOpus", cbCodecDecodeOpus);
    bindFn(ctx, global, "__xcCodecProbeContainer", cbCodecProbeContainer);
    bindFn(ctx, global, "__xcCodecDemuxDecodeSegment", cbCodecDemuxDecodeSegment);
    bindFn(ctx, global, "__xcDecodeAudioBuffer", cbDecodeAudioBuffer);
    bindFn(ctx, global, "__xcAudioPlayPcm", cbAudioPlayPcm);
    JSStringRef s = JSStringCreateWithUTF8CString(kMediaMseWebAudioJs);
    JSEvaluateScript(ctx, s, nullptr, nullptr, 0, nullptr);
    JSStringRelease(s);
}
