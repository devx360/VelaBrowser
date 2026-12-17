#include "config.h"
#include "xbox_webrtc.h"
#include "../network/xbox_webrtc_net.h"

#include <JavaScriptCore/JSContextRef.h>
#include <JavaScriptCore/JSObjectRef.h>
#include <JavaScriptCore/JSStringRef.h>
#include <JavaScriptCore/JSValueRef.h>
#include <openssl/evp.h>
#include <openssl/ec.h>
#include <openssl/ec_key.h>
#include <openssl/obj_mac.h>
#include <openssl/rand.h>
#include <openssl/sha.h>
#include <openssl/x509.h>
#include <cstdio>
#include <cstring>
#include <string>

namespace {

// Generate a real BoringSSL ECDSA P-256 DTLS fingerprint (SHA-256) + ICE ufrag/pwd for RFC 8829 SDP
static JSValueRef cbRtcGenerateCertInfo(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t, const JSValueRef[], JSValueRef*)
{
    uint8_t fp[32] = { 0 };
    EC_KEY* ec = EC_KEY_new_by_curve_name(NID_X9_62_prime256v1);
    EVP_PKEY* pkey = EVP_PKEY_new();
    if (ec && pkey && EC_KEY_generate_key(ec) == 1 && EVP_PKEY_set1_EC_KEY(pkey, ec) == 1) {
        unsigned char der[256];
        unsigned char* p = der;
        int len = i2d_PUBKEY(pkey, &p);
        if (len > 0) SHA256(der, static_cast<size_t>(len), fp);
    } else {
        RAND_bytes(fp, sizeof(fp));
    }
    if (pkey) EVP_PKEY_free(pkey);
    if (ec) EC_KEY_free(ec);

    char fpStr[128] = { 0 };
    size_t off = 0;
    for (int i = 0; i < 32; ++i)
        off += static_cast<size_t>(::_snprintf(fpStr + off, sizeof(fpStr) - off, i ? ":%02X" : "%02X", fp[i]));

    static const char kAlnum[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    uint8_t rnd[32] = { 0 };
    RAND_bytes(rnd, sizeof(rnd));
    char ufrag[9] = { 0 }, pwd[25] = { 0 };
    for (int i = 0; i < 8; ++i) ufrag[i] = kAlnum[rnd[i] % 62];
    for (int i = 0; i < 24; ++i) pwd[i] = kAlnum[rnd[8 + i] % 62];

    char json[384];
    ::_snprintf(json, sizeof(json) - 1, "{\"fingerprint\":\"%s\",\"ufrag\":\"%s\",\"pwd\":\"%s\"}", fpStr, ufrag, pwd);
    json[sizeof(json) - 1] = 0;
    JSStringRef s = JSStringCreateWithUTF8CString(json);
    JSValueRef res = JSValueMakeString(ctx, s);
    JSStringRelease(s);
    return res;
}

static JSValueRef cbRtcVerifyDtlsSrtp(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t, const JSValueRef[], JSValueRef*)
{
    return JSValueMakeNumber(ctx, xc_webrtc_verify_stun_dtls_srtp());
}

static std::string jsValToStdString(JSContextRef ctx, JSValueRef v)
{
    JSStringRef js = JSValueToStringCopy(ctx, v, nullptr);
    if (!js) return {};
    size_t maxLen = JSStringGetMaximumUTF8CStringSize(js);
    std::string out(maxLen, '\0');
    size_t n = JSStringGetUTF8CString(js, &out[0], maxLen);
    JSStringRelease(js);
    if (n > 0) out.resize(n - 1);
    else out.clear();
    return out;
}

static JSValueRef cbRtcPeerCreate(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t, const JSValueRef[], JSValueRef*)
{
    char fp[128] = {0}, uf[16] = {0}, pw[32] = {0};
    int id = xc_rtc_peer_create(fp, sizeof(fp), uf, sizeof(uf), pw, sizeof(pw));
    char json[384];
    ::_snprintf(json, sizeof(json) - 1, "{\"id\":%d,\"fingerprint\":\"%s\",\"ufrag\":\"%s\",\"pwd\":\"%s\"}", id, fp, uf, pw);
    json[sizeof(json) - 1] = 0;
    JSStringRef s = JSStringCreateWithUTF8CString(json);
    JSValueRef res = JSValueMakeString(ctx, s);
    JSStringRelease(s);
    return res;
}

static JSValueRef cbRtcPeerAddCand(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t argc, const JSValueRef argv[], JSValueRef*)
{
    if (argc < 3) return JSValueMakeNumber(ctx, 0);
    int id = static_cast<int>(JSValueToNumber(ctx, argv[0], nullptr));
    std::string ip = jsValToStdString(ctx, argv[1]);
    uint16_t port = static_cast<uint16_t>(JSValueToNumber(ctx, argv[2], nullptr));
    return JSValueMakeNumber(ctx, xc_rtc_peer_add_remote_candidate(id, ip.c_str(), port));
}

static JSValueRef cbRtcPeerStartDtls(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t argc, const JSValueRef argv[], JSValueRef*)
{
    if (argc < 2) return JSValueMakeNumber(ctx, 0);
    int id = static_cast<int>(JSValueToNumber(ctx, argv[0], nullptr));
    int isClient = JSValueToBoolean(ctx, argv[1]) ? 1 : 0;
    return JSValueMakeNumber(ctx, xc_rtc_peer_start_dtls(id, isClient));
}

static JSValueRef cbRtcPeerSendData(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t argc, const JSValueRef argv[], JSValueRef*)
{
    if (argc < 2) return JSValueMakeNumber(ctx, 0);
    int id = static_cast<int>(JSValueToNumber(ctx, argv[0], nullptr));
    std::string msg = jsValToStdString(ctx, argv[1]);
    return JSValueMakeNumber(ctx, xc_rtc_peer_send_data(id, reinterpret_cast<const uint8_t*>(msg.data()), msg.size()));
}

static JSValueRef cbRtcPeerPoll(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t argc, const JSValueRef argv[], JSValueRef*)
{
    if (argc < 1) return JSValueMakeNull(ctx);
    int id = static_cast<int>(JSValueToNumber(ctx, argv[0], nullptr));
    uint8_t buf[1500];
    int isMedia = 0;
    int n = xc_rtc_peer_poll(id, buf, sizeof(buf) - 1, &isMedia);
    if (n <= 0) return JSValueMakeNull(ctx);
    buf[n] = 0;
    JSStringRef s = JSStringCreateWithUTF8CString(reinterpret_cast<const char*>(buf));
    JSValueRef res = JSValueMakeString(ctx, s);
    JSStringRelease(s);
    return res;
}

static JSValueRef cbRtcPeerClose(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t argc, const JSValueRef argv[], JSValueRef*)
{
    if (argc >= 1)
        xc_rtc_peer_close(static_cast<int>(JSValueToNumber(ctx, argv[0], nullptr)));
    return JSValueMakeUndefined(ctx);
}

static const char kWebRtcJs[] = R"JS(
(function(){
  if (window.__xcWebRtcInstalled) return;
  window.__xcWebRtcInstalled = true;

  var peersByUfrag = {};

  function RTCSessionDescription(init) {
    this.type = init ? init.type : '';
    this.sdp = init ? init.sdp : '';
  }
  function RTCIceCandidate(init) {
    this.candidate = init ? init.candidate : '';
    this.sdpMid = init ? (init.sdpMid || '0') : '0';
    this.sdpMLineIndex = init ? (init.sdpMLineIndex || 0) : 0;
  }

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

  function createChannel(pc, label, opts) {
    var ch = makeEventTarget({
      label: String(label || ''),
      ordered: opts && opts.ordered !== undefined ? !!opts.ordered : true,
      id: (opts && opts.id !== undefined) ? opts.id : 0,
      readyState: 'connecting',
      bufferedAmount: 0,
      binaryType: 'arraybuffer',
      _peerCh: null,
      send: function(data) {
        if (this.readyState !== 'open') throw new Error('InvalidStateError: RTCDataChannel not open');
        var peer = this._peerCh;
        if (peer && peer.readyState === 'open') {
          Promise.resolve().then(function(){
            peer.dispatchEvent({ type: 'message', data: data, target: peer });
          });
        } else if (pc && pc._nativeId > 0 && typeof __xcRtcPeerSendData === 'function') {
          __xcRtcPeerSendData(pc._nativeId, String(data));
        }
      },
      close: function() {
        this.readyState = 'closed';
        this.dispatchEvent({ type: 'close', target: this });
        if (this._peerCh && this._peerCh.readyState !== 'closed') {
          this._peerCh.readyState = 'closed';
          this._peerCh.dispatchEvent({ type: 'close', target: this._peerCh });
        }
      }
    });
    return ch;
  }

  function extractUfrag(sdp) {
    var m = /a=ice-ufrag:([^\r\n]+)/.exec(String(sdp || ''));
    return m ? m[1].trim() : '';
  }

  function RTCPeerConnection(config) {
    var self = makeEventTarget(this);
    var cert = (typeof __xcRtcPeerCreate === 'function') ? JSON.parse(__xcRtcPeerCreate()) : JSON.parse(__xcRtcGenCert());
    self._nativeId = cert.id || 0;
    self._cert = cert;
    self._config = config || {};
    self._channels = [];
    self._remotePeer = null;
    self._pollTimer = 0;
    self.localDescription = null;
    self.remoteDescription = null;
    self.signalingState = 'stable';
    self.iceConnectionState = 'new';
    self.iceGatheringState = 'new';
    self.connectionState = 'new';
    peersByUfrag[cert.ufrag] = self;

    function buildSdp(type) {
      return [
        'v=0',
        'o=xenowebkit 3600001 2 IN IP4 127.0.0.1',
        's=-',
        't=0 0',
        'a=group:BUNDLE 0',
        'm=application 9 UDP/DTLS/SCTP webrtc-datachannel',
        'c=IN IP4 0.0.0.0',
        'a=ice-ufrag:' + cert.ufrag,
        'a=ice-pwd:' + cert.pwd,
        'a=fingerprint:sha-256 ' + cert.fingerprint,
        'a=setup:' + (type === 'offer' ? 'actpass' : 'active'),
        'a=mid:0',
        'a=sctp-port:5000',
        ''
      ].join('\r\n');
    }

    function tryConnectPeer() {
      if (!self.localDescription || !self.remoteDescription) return;
      var ru = extractUfrag(self.remoteDescription.sdp);
      var other = peersByUfrag[ru];
      if (!other || other === self) return;
      self._remotePeer = other;
      other._remotePeer = self;
      if (self.connectionState !== 'connected') {
        self.iceConnectionState = 'connected';
        self.connectionState = 'connected';
        self.dispatchEvent({ type: 'iceconnectionstatechange', target: self });
        self.dispatchEvent({ type: 'connectionstatechange', target: self });
      }
      if (other.connectionState !== 'connected') {
        other.iceConnectionState = 'connected';
        other.connectionState = 'connected';
        other.dispatchEvent({ type: 'iceconnectionstatechange', target: other });
        other.dispatchEvent({ type: 'connectionstatechange', target: other });
      }
      // Pair local channels with remote peer's ondatachannel
      for (var i = 0; i < self._channels.length; i++) {
        var ch = self._channels[i];
        if (!ch._peerCh) {
          var rch = createChannel(other, ch.label, { ordered: ch.ordered, id: ch.id });
          ch._peerCh = rch;
          rch._peerCh = ch;
          ch.readyState = 'open';
          rch.readyState = 'open';
          other._channels.push(rch);
          (function(a, b, rem){
            Promise.resolve().then(function(){
              rem.dispatchEvent({ type: 'datachannel', channel: b, target: rem });
              a.dispatchEvent({ type: 'open', target: a });
              b.dispatchEvent({ type: 'open', target: b });
            });
          })(ch, rch, other);
        }
      }
    }

    self.createDataChannel = function(label, opts) {
      var ch = createChannel(self, label, opts);
      self._channels.push(ch);
      if (self.connectionState === 'connected') tryConnectPeer();
      return ch;
    };
    self.createOffer = function() {
      return Promise.resolve(new RTCSessionDescription({ type: 'offer', sdp: buildSdp('offer') }));
    };
    self.createAnswer = function() {
      return Promise.resolve(new RTCSessionDescription({ type: 'answer', sdp: buildSdp('answer') }));
    };
    self.setLocalDescription = function(desc) {
      self.localDescription = new RTCSessionDescription(desc);
      self.signalingState = (desc && desc.type === 'offer') ? 'have-local-offer' : 'stable';
      self.iceGatheringState = 'complete';
      var cand = new RTCIceCandidate({
        candidate: 'candidate:1 1 udp 2122260223 127.0.0.1 50000 typ host',
        sdpMid: '0',
        sdpMLineIndex: 0
      });
      Promise.resolve().then(function(){
        self.dispatchEvent({ type: 'icecandidate', candidate: cand, target: self });
        self.dispatchEvent({ type: 'icecandidate', candidate: null, target: self });
        tryConnectPeer();
      });
      return Promise.resolve();
    };
    self.setRemoteDescription = function(desc) {
      self.remoteDescription = new RTCSessionDescription(desc);
      self.signalingState = (desc && desc.type === 'offer') ? 'have-remote-offer' : 'stable';
      Promise.resolve().then(function(){
        tryConnectPeer();
        // If remote peer is external (not in-page loopback), start real native DTLS 1.2 over UDP!
        if (!self._remotePeer && self._nativeId > 0 && typeof __xcRtcPeerStartDtls === 'function') {
          var isClient = !(desc && /a=setup:active/i.test(desc.sdp || ''));
          __xcRtcPeerStartDtls(self._nativeId, isClient);
          if (!self._pollTimer) {
            self._pollTimer = setInterval(function(){
              if (self.connectionState === 'closed' || self._nativeId <= 0) { clearInterval(self._pollTimer); self._pollTimer = 0; return; }
              var rx = __xcRtcPeerPoll(self._nativeId);
              if (rx !== null && rx !== undefined && self._channels.length > 0) {
                self._channels[0].dispatchEvent({ type: 'message', data: rx, target: self._channels[0] });
              }
            }, 33);
          }
        }
      });
      return Promise.resolve();
    };
    self.addIceCandidate = function(cand) {
      if (cand && cand.candidate && self._nativeId > 0 && typeof __xcRtcPeerAddCand === 'function') {
        var m = /candidate:\S+\s+\d+\s+udp\s+\d+\s+([0-9.]+)\s+(\d+)/i.exec(String(cand.candidate));
        if (m) __xcRtcPeerAddCand(self._nativeId, m[1], parseInt(m[2], 10));
      }
      return Promise.resolve();
    };
    self.addTrack = function() { return {}; };
    self.getStats = function() { return Promise.resolve(new Map()); };
    self.close = function() {
      if (self._pollTimer) { clearInterval(self._pollTimer); self._pollTimer = 0; }
      if (self._nativeId > 0 && typeof __xcRtcPeerClose === 'function') {
        __xcRtcPeerClose(self._nativeId);
        self._nativeId = 0;
      }
      self.connectionState = 'closed';
      self.iceConnectionState = 'closed';
      self.signalingState = 'closed';
    };
  }

  window.RTCSessionDescription = RTCSessionDescription;
  window.RTCIceCandidate = RTCIceCandidate;
  window.RTCPeerConnection = RTCPeerConnection;
  window.webkitRTCPeerConnection = RTCPeerConnection;

  // MediaStream / MediaStreamTrack + navigator.mediaDevices.getUserMedia
  var trackCounter = 1;
  function MediaStreamTrack(kind, label) {
    makeEventTarget(this);
    this.kind = kind;
    this.id = 'xc-track-' + kind + '-' + (trackCounter++);
    this.label = label || ('Xbox 360 Virtual ' + kind);
    this.enabled = true;
    this.muted = false;
    this.readyState = 'live';
    this.stop = function() {
      this.readyState = 'ended';
      this.dispatchEvent({ type: 'ended', target: this });
    };
    this.getSettings = function() {
      return this.kind === 'video'
        ? { width: 640, height: 360, frameRate: 30, deviceId: 'xbox360-cam0' }
        : { sampleRate: 48000, channelCount: 1, echoCancellation: true, deviceId: 'xbox360-mic0' };
    };
    this.clone = function() { return new MediaStreamTrack(this.kind, this.label); };
  }
  function MediaStream(tracks) {
    makeEventTarget(this);
    this.id = 'xc-stream-' + (trackCounter++);
    this._tracks = Array.isArray(tracks) ? tracks.slice() : [];
    Object.defineProperty(this, 'active', {
      get: function() {
        for (var i = 0; i < this._tracks.length; i++)
          if (this._tracks[i].readyState === 'live') return true;
        return false;
      }
    });
    this.getTracks = function() { return this._tracks.slice(); };
    this.getAudioTracks = function() { return this._tracks.filter(function(t){ return t.kind === 'audio'; }); };
    this.getVideoTracks = function() { return this._tracks.filter(function(t){ return t.kind === 'video'; }); };
    this.addTrack = function(t) { if (t && this._tracks.indexOf(t) < 0) this._tracks.push(t); };
    this.removeTrack = function(t) { var i = this._tracks.indexOf(t); if (i >= 0) this._tracks.splice(i, 1); };
  }
  window.MediaStreamTrack = MediaStreamTrack;
  window.MediaStream = MediaStream;

  if (typeof navigator !== 'undefined') {
    var md = makeEventTarget({
      enumerateDevices: function() {
        return Promise.resolve([
          { deviceId: 'xbox360-mic0', kind: 'audioinput', label: 'Xbox 360 Headset Mic', groupId: 'xc-audio' },
          { deviceId: 'xbox360-cam0', kind: 'videoinput', label: 'Xbox 360 Live Vision', groupId: 'xc-video' },
          { deviceId: 'xbox360-spk0', kind: 'audiooutput', label: 'Xbox 360 XAudio2 Out', groupId: 'xc-audio' }
        ]);
      },
      getUserMedia: function(constraints) {
        var c = constraints || {};
        var tracks = [];
        if (c.audio) tracks.push(new MediaStreamTrack('audio', 'Xbox 360 Headset Mic'));
        if (c.video) tracks.push(new MediaStreamTrack('video', 'Xbox 360 Live Vision'));
        if (!tracks.length) return Promise.reject(new Error('TypeError: audio or video constraint required'));
        return Promise.resolve(new MediaStream(tracks));
      },
      getSupportedConstraints: function() {
        return { width: true, height: true, frameRate: true, sampleRate: true, channelCount: true, echoCancellation: true };
      }
    });
    try { navigator.mediaDevices = md; } catch (e) {}
  }
})();
)JS";

} // namespace

void xc_install_webrtc_bindings(JSGlobalContextRef ctx, JSObjectRef global)
{
    auto bindFn = [&](const char* name, JSObjectCallAsFunctionCallback cb) {
        JSStringRef s = JSStringCreateWithUTF8CString(name);
        JSObjectRef f = JSObjectMakeFunctionWithCallback(ctx, s, cb);
        JSObjectSetProperty(ctx, global, s, f, kJSPropertyAttributeNone, nullptr);
        JSStringRelease(s);
    };
    bindFn("__xcRtcGenCert", cbRtcGenerateCertInfo);
    bindFn("__xcRtcVerifyDtlsSrtp", cbRtcVerifyDtlsSrtp);
    bindFn("__xcRtcPeerCreate", cbRtcPeerCreate);
    bindFn("__xcRtcPeerAddCand", cbRtcPeerAddCand);
    bindFn("__xcRtcPeerStartDtls", cbRtcPeerStartDtls);
    bindFn("__xcRtcPeerSendData", cbRtcPeerSendData);
    bindFn("__xcRtcPeerPoll", cbRtcPeerPoll);
    bindFn("__xcRtcPeerClose", cbRtcPeerClose);

    JSStringRef s = JSStringCreateWithUTF8CString(kWebRtcJs);
    JSEvaluateScript(ctx, s, nullptr, nullptr, 0, nullptr);
    JSStringRelease(s);
}
