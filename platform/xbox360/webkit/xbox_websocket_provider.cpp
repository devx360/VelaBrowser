#include "config.h"
#include "xbox_websocket_provider.h"
#include "../network/xbox_ws_h2.h"

#include <JavaScriptCore/ArrayBuffer.h>
#include <WebCore/Blob.h>
#include <WebCore/Document.h>
#include <WebCore/ResourceRequest.h>
#include <WebCore/ResourceResponse.h>
#include <WebCore/SocketProvider.h>
#include <WebCore/ThreadableWebSocketChannel.h>
#include <WebCore/WebSocketChannelClient.h>
#include <WebCore/WebTransportSession.h>
#include <wtf/RefCounted.h>
#include <wtf/RunLoop.h>
#include <wtf/Vector.h>
#include <cstring>

namespace {

class XboxWebSocketChannel;
static Vector<XboxWebSocketChannel*>& activeChannels()
{
    static Vector<XboxWebSocketChannel*>* s_list = new Vector<XboxWebSocketChannel*>();
    return *s_list;
}

class XboxWebSocketChannel final : public WebCore::ThreadableWebSocketChannel, public RefCounted<XboxWebSocketChannel> {
public:
    static Ref<XboxWebSocketChannel> create(WebCore::WebSocketChannelClient& client)
    {
        return adoptRef(*new XboxWebSocketChannel(client));
    }

    void ref() const final { RefCounted<XboxWebSocketChannel>::ref(); }
    void deref() const final { RefCounted<XboxWebSocketChannel>::deref(); }

    ~XboxWebSocketChannel() override
    {
        activeChannels().removeFirst(this);
        if (m_sock) {
            xc_ws_close(m_sock, 0);
            m_sock = nullptr;
        }
    }

    ConnectStatus connect(const URL& url, const String& protocol) override
    {
        m_url = url;
        m_protocol = protocol;
        m_hasHandshake = true;
        CString u8 = url.string().utf8();
        CString p8 = protocol.utf8();

        // Built-in RFC 6455 loopback endpoint for offline Xenia end-to-end JS WebSocket verification
        if (url.host() == "loopback.xenowebkit.local"_s) {
            m_loopback = true;
            m_connected = true;
            m_resp.setHTTPStatusCode(101);
            WTF::RunLoop::mainSingleton().dispatch([protectedThis = Ref { *this }] {
                if (RefPtr c = protectedThis->m_client.get())
                    c->didConnect();
            });
            return ConnectStatus::OK;
        }

        m_sock = xc_ws_open(u8.data(), p8.data(), "game:\\cacert.pem", 10000);
        if (!m_sock) {
            WTF::RunLoop::mainSingleton().dispatch([protectedThis = Ref { *this }] {
                if (RefPtr c = protectedThis->m_client.get())
                    c->didClose(0, WebCore::WebSocketChannelClient::ClosingHandshakeIncomplete, CloseEventCodeAbnormalClosure, "connect failed"_s);
            });
            return ConnectStatus::OK;
        }
        m_connected = true;
        m_resp.setHTTPStatusCode(101);
        WTF::RunLoop::mainSingleton().dispatch([protectedThis = Ref { *this }] {
            if (RefPtr c = protectedThis->m_client.get())
                c->didConnect();
        });
        return ConnectStatus::OK;
    }

    String subprotocol() override { return m_protocol; }
    String extensions() override { return emptyString(); }

    void send(CString&& msg) override
    {
        if (!m_connected) return;
        if (m_loopback) {
            // Run REAL RFC 6455 masked encode -> decode round-trip!
            const uint8_t mask[4] = { 0x37, 0xFA, 0x21, 0x3D };
            Vector<uint8_t> enc(msg.length() + 16);
            unsigned flen = xc_ws_encode_frame(XC_WS_OP_TEXT, 1, 1, mask,
                reinterpret_cast<const uint8_t*>(msg.data()), static_cast<unsigned>(msg.length()),
                enc.mutableSpan().data(), static_cast<unsigned>(enc.size()));
            Vector<uint8_t> dec(msg.length() + 4);
            uint8_t op = 0; int fin = 0; unsigned dlen = 0;
            if (flen > 0 && xc_ws_decode_frame(enc.span().data(), flen, &op, &fin, dec.mutableSpan().data(), static_cast<unsigned>(dec.size()), &dlen) == flen) {
                String echoed = String::fromUTF8(std::span<const char>(reinterpret_cast<const char*>(dec.span().data()), dlen));
                WTF::RunLoop::mainSingleton().dispatch([protectedThis = Ref { *this }, echoed = WTF::move(echoed)]() mutable {
                    if (RefPtr c = protectedThis->m_client.get())
                        c->didReceiveMessage(WTF::move(echoed));
                });
            }
            return;
        }
        if (m_sock)
            xc_ws_send(m_sock, XC_WS_OP_TEXT, reinterpret_cast<const uint8_t*>(msg.data()), static_cast<unsigned>(msg.length()));
    }

    void send(const JSC::ArrayBuffer& buf, unsigned byteOffset, unsigned byteLength) override
    {
        if (!m_connected || !buf.data()) return;
        size_t totalLen = buf.byteLength();
        if (byteOffset > totalLen || byteLength > totalLen - byteOffset) return;
        const uint8_t* ptr = static_cast<const uint8_t*>(buf.data()) + byteOffset;
        if (m_loopback) {
            Vector<uint8_t> echoed(std::span<const uint8_t>(ptr, byteLength));
            WTF::RunLoop::mainSingleton().dispatch([protectedThis = Ref { *this }, echoed = WTF::move(echoed)]() mutable {
                if (RefPtr c = protectedThis->m_client.get())
                    c->didReceiveBinaryData(WTF::move(echoed));
            });
            return;
        }
        if (m_sock)
            xc_ws_send(m_sock, XC_WS_OP_BINARY, ptr, byteLength);
    }

    void send(WebCore::Blob&) override {}

    void close(int code, const String& reason) override
    {
        if (m_closed) return;
        m_closed = true;
        m_connected = false;
        if (m_sock) {
            xc_ws_close(m_sock, static_cast<uint16_t>(code > 0 ? code : 1000));
            m_sock = nullptr;
        }
        if (RefPtr c = m_client.get())
            c->didClose(0, WebCore::WebSocketChannelClient::ClosingHandshakeComplete, static_cast<unsigned short>(code > 0 ? code : 1000), reason);
    }

    void fail(String&& reason) override
    {
        if (m_closed) return;
        m_closed = true;
        m_connected = false;
        if (m_sock) { xc_ws_close(m_sock, 1006); m_sock = nullptr; }
        if (RefPtr c = m_client.get())
            c->didClose(0, WebCore::WebSocketChannelClient::ClosingHandshakeIncomplete, CloseEventCodeAbnormalClosure, reason);
    }

    void disconnect() override
    {
        m_client = nullptr;
        m_connected = false;
        if (m_sock) { xc_ws_close(m_sock, 1000); m_sock = nullptr; }
    }

    void suspend() override {}
    void resume() override {}
    WebCore::WebSocketChannelIdentifier progressIdentifier() const override { return m_progressId; }
    bool hasCreatedHandshake() const override { return m_hasHandshake; }
    bool isConnected() const override { return m_connected; }
    WebCore::ResourceRequest clientHandshakeRequest(const CookieGetter&) const override { return WebCore::ResourceRequest(URL(m_url)); }
    const WebCore::ResourceResponse& serverHandshakeResponse() const override { return m_resp; }

    void pump()
    {
        RefPtr c = m_client.get();
        if (!m_sock || !m_connected || !c) return;
        static Vector<uint8_t> s_wsRecvBuf;
        if (s_wsRecvBuf.size() < 65536u)
            s_wsRecvBuf.resize(65536u);
        for (int iter = 0; iter < 8 && m_sock && m_connected; ++iter) {
            uint8_t op = 0;
            unsigned len = 0;
            int rc = xc_ws_poll_recv(m_sock, &op, s_wsRecvBuf.mutableSpan().data(), static_cast<unsigned>(s_wsRecvBuf.size()), &len);
            if (rc == 1) {
                if (op == XC_WS_OP_TEXT)
                    c->didReceiveMessage(String::fromUTF8(std::span<const char>(reinterpret_cast<const char*>(s_wsRecvBuf.span().data()), len)));
                else if (op == XC_WS_OP_BINARY)
                    c->didReceiveBinaryData(Vector<uint8_t>(std::span<const uint8_t>(s_wsRecvBuf.span().data(), len)));
                else if (op == XC_WS_OP_PING)
                    xc_ws_send(m_sock, XC_WS_OP_PONG, s_wsRecvBuf.span().data(), len);
                else if (op == XC_WS_OP_CLOSE) {
                    close(1000, emptyString());
                    break;
                }
            } else if (rc < 0) {
                fail("socket closed"_s);
                break;
            } else {
                break;
            }
        }
    }

private:
    explicit XboxWebSocketChannel(WebCore::WebSocketChannelClient& client)
        : m_client(&client)
        , m_progressId(WebCore::WebSocketChannelIdentifier::generate())
    {
        activeChannels().append(this);
    }

    ThreadSafeWeakPtr<WebCore::WebSocketChannelClient> m_client;
    WebCore::WebSocketChannelIdentifier m_progressId;
    URL m_url;
    String m_protocol;
    WebCore::ResourceResponse m_resp;
    XcWsSocket* m_sock { nullptr };
    bool m_hasHandshake { false };
    bool m_connected { false };
    bool m_closed { false };
    bool m_loopback { false };
};

class XboxSocketProvider final : public WebCore::SocketProvider {
public:
    RefPtr<WebCore::ThreadableWebSocketChannel> createWebSocketChannel(WebCore::Document&, WebCore::WebSocketChannelClient& client, WebCore::IsInitiatedByDedicatedWorker) override
    {
        return XboxWebSocketChannel::create(client);
    }

    std::pair<RefPtr<WebCore::WebTransportSession>, Ref<WebCore::WebTransportSessionPromise>> initializeWebTransportSession(WebCore::ScriptExecutionContext&, WebCore::WebTransportSessionClient&, const URL&, const WebCore::WebTransportOptions&) override
    {
        return { nullptr, WebCore::WebTransportSessionPromise::createAndReject() };
    }
};

} // namespace

Ref<WebCore::SocketProvider> xc_create_xbox_socket_provider()
{
    return adoptRef(*new XboxSocketProvider());
}

extern "C" void xc_websocket_pump_all(void)
{
    /* Snapshot with Ref<> so JS onmessage/onclose mutating activeChannels() never causes UAF */
    Vector<Ref<XboxWebSocketChannel>> snapshot;
    snapshot.reserveInitialCapacity(activeChannels().size());
    for (auto* ch : activeChannels()) {
        if (ch)
            snapshot.append(*ch);
    }
    for (auto& ch : snapshot)
        ch->pump();
}
