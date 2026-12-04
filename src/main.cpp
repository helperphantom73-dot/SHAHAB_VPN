// SHAHAB VPN // CLEAN MINIMALIST ENGINE v3
#include "imgui.h"
#include "imgui_impl_android.h"
#include "imgui_impl_opengl3.h"
#include "qrcodegen.hpp"

#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <android/asset_manager.h>
#include <android/configuration.h>
#include <android_native_app_glue.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <jni.h>
#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#ifndef SHAHAB_REPO
#define SHAHAB_REPO "owner/repo"
#endif

namespace Pal {
    constexpr ImU32 BG        = IM_COL32(10, 12, 16, 255);
    constexpr ImU32 CARD      = IM_COL32(20, 24, 33, 255);
    constexpr ImU32 CARD_ALT  = IM_COL32(28, 34, 46, 255);
    constexpr ImU32 BORDER    = IM_COL32(255, 255, 255, 22);
    constexpr ImU32 TEXT_PRI  = IM_COL32(245, 247, 252, 255);
    constexpr ImU32 TEXT_SEC  = IM_COL32(142, 154, 178, 255);
    constexpr ImU32 GREEN     = IM_COL32(24, 219, 147, 255);
    constexpr ImU32 GREEN_BG  = IM_COL32(24, 219, 147, 34);
    constexpr ImU32 AMBER     = IM_COL32(245, 176, 37, 255);
    constexpr ImU32 AMBER_BG  = IM_COL32(245, 176, 37, 34);
    constexpr ImU32 BLUE      = IM_COL32(72, 180, 255, 255);
    constexpr ImU32 BLUE_BG   = IM_COL32(72, 180, 255, 34);
    constexpr ImU32 RED       = IM_COL32(255, 78, 106, 255);
}

struct Node {
    std::string rawUri;
    std::string proto;
    std::string tag;
    std::string host;
    int port = 443;
    std::string idOrPass;
    std::string remark;
    std::map<std::string, std::string> q;
    int tcpMs = 9999;
    int delayMs = 9999;
    bool tested = false;
};

enum class VpnState : int { Idle = 0, Connecting = 1, Connected = 2, Error = 3 };

static JavaVM* g_vm = nullptr;
static jobject g_activity = nullptr;
static jclass g_hostClass = nullptr;

static EGLDisplay g_eglDisplay = EGL_NO_DISPLAY;
static EGLSurface g_eglSurface = EGL_NO_SURFACE;
static EGLContext g_eglContext = EGL_NO_CONTEXT;
static bool g_initialized = false;
static float g_dp = 2.6f;

static ImFont* g_fHero  = nullptr;
static ImFont* g_fTitle = nullptr;
static ImFont* g_fBody  = nullptr;
static ImFont* g_fMicro = nullptr;

static std::mutex g_stateMtx;
static std::vector<Node> g_nodes;
static int g_activeIdx = -1;
static VpnState g_vpnState = VpnState::Idle;
static std::string g_statusMsg = "Tap Connect to start";
static std::atomic<bool> g_isSyncing{false};
static std::atomic<bool> g_isProbing{false};
static std::atomic<int> g_probedCount{0};
static std::atomic<int> g_probeTotal{0};
static std::atomic<int64_t> g_rxRate{0};
static std::atomic<int64_t> g_txRate{0};

static int g_activeTab = 0; // 0=VPN, 1=SERVERS, 2=QR
static float g_copyTimer = 0.0f;
static float g_nodesScrollY = 0.0f;
static float g_nodesScrollVel = 0.0f;
static ImVec2 g_dragStart(0, 0);
static bool g_draggingList = false;
static bool g_dragMoved = false;

static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

static std::string sanitizeAscii(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (unsigned char c : in) {
        if (c >= 0x20 && c <= 0x7E) out.push_back((char)c);
    }
    size_t s = out.find_first_not_of(" -_|•");
    if (s == std::string::npos) return "";
    size_t e = out.find_last_not_of(" -_|•");
    out = out.substr(s, e - s + 1);
    if (out.size() > 22) out = out.substr(0, 22);
    return out;
}

static std::string urlDecode(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '%' && i + 2 < in.size()) {
            unsigned int val = 0;
            if (sscanf(in.substr(i + 1, 2).c_str(), "%x", &val) == 1) {
                out.push_back((char)val);
                i += 2;
                continue;
            }
        } else if (in[i] == '+') { out.push_back(' '); continue; }
        out.push_back(in[i]);
    }
    return out;
}

static std::string base64Decode(const std::string& in) {
    static const int T[256] = {
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,62,-1,62,-1,63,52,53,54,55,56,57,58,59,60,61,-1,-1,-1,-1,-1,-1,
        -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,-1,-1,-1,-1,63,
        -1,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,41,42,43,44,45,46,47,48,49,50,51,-1,-1,-1,-1,-1
    };
    std::string out;
    int val = 0, valb = -8;
    for (unsigned char c : in) {
        if (c == '=') break;
        if (c >= 128 || T[c] == -1) continue;
        val = (val << 6) + T[c];
        valb += 6;
        if (valb >= 0) { out.push_back(char((val >> valb) & 0xFF)); valb -= 8; }
    }
    return out;
}

static std::string jsonEsc(const std::string& s) {
    std::string o;
    o.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '"':  o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\n': o += "\\n";  break;
            case '\r': o += "\\r";  break;
            case '\t': o += "\\t";  break;
            default: if (c >= 0x20 && c < 0x7F) o.push_back((char)c);
        }
    }
    return o;
}

static std::string jsonGetStr(const std::string& json, const std::string& key) {
    std::string pat = "\"" + key + "\"";
    size_t pos = json.find(pat);
    if (pos == std::string::npos) return "";
    pos = json.find(':', pos + pat.size());
    if (pos == std::string::npos) return "";
    while (pos + 1 < json.size() && (json[pos + 1] == ' ' || json[pos + 1] == '\t')) ++pos;
    if (pos + 1 >= json.size()) return "";
    if (json[pos + 1] == '"') {
        size_t s = pos + 2, e = s;
        while (e < json.size() && !(json[e] == '"' && json[e - 1] != '\\')) ++e;
        return json.substr(s, e - s);
    }
    size_t s = pos + 1, e = s;
    while (e < json.size() && json[e] != ',' && json[e] != '}') ++e;
    std::string num = json.substr(s, e - s);
    num.erase(std::remove_if(num.begin(), num.end(), ::isspace), num.end());
    return num;
}

static std::string getQ(const Node& n, const std::string& k, const std::string& def = "") {
    auto it = n.q.find(k);
    return (it != n.q.end() && !it->second.empty()) ? it->second : def;
}

static bool parseAuthority(const std::string& auth, std::string& host, int& port) {
    if (auth.empty()) return false;
    if (auth.front() == '[') {
        size_t rb = auth.find(']');
        if (rb == std::string::npos) return false;
        host = auth.substr(1, rb - 1);
        size_t col = auth.find(':', rb);
        port = (col != std::string::npos) ? std::atoi(auth.substr(col + 1).c_str()) : 443;
    } else {
        size_t col = auth.rfind(':');
        if (col != std::string::npos) {
            host = auth.substr(0, col);
            port = std::atoi(auth.substr(col + 1).c_str());
        } else { host = auth; port = 443; }
    }
    return !host.empty() && port > 0 && port <= 65535;
}

static bool parseNodeUri(const std::string& raw, Node& out) {
    std::string uri = raw;
    while (!uri.empty() && (uri.back() == '\r' || uri.back() == '\n' || uri.back() == ' ')) uri.pop_back();
    if (uri.size() < 12) return false;
    out = Node{};
    out.rawUri = uri;

    size_t sep = uri.find("://");
    if (sep == std::string::npos) return false;
    std::string scheme = uri.substr(0, sep);
    std::transform(scheme.begin(), scheme.end(), scheme.begin(), ::tolower);
    std::string rest = uri.substr(sep + 3);

    if (scheme == "vmess") {
        std::string dec = base64Decode(rest);
        if (dec.find('{') == std::string::npos) return false;
        out.proto = "VMESS";
        out.host = jsonGetStr(dec, "add");
        out.port = std::atoi(jsonGetStr(dec, "port").c_str());
        out.idOrPass = jsonGetStr(dec, "id");
        out.remark = sanitizeAscii(jsonGetStr(dec, "ps"));
        out.q["type"] = jsonGetStr(dec, "net");
        out.q["security"] = jsonGetStr(dec, "tls");
        out.q["host"] = jsonGetStr(dec, "host");
        out.q["path"] = jsonGetStr(dec, "path");
        out.q["sni"] = jsonGetStr(dec, "sni");
        out.q["fp"] = jsonGetStr(dec, "fp");
        out.tag = (out.q["security"] == "tls") ? "TLS" : "TCP";
        if (out.remark.empty()) out.remark = out.host;
        return !out.host.empty() && out.port > 0 && !out.idOrPass.empty();
    }

    size_t hash = rest.find('#');
    if (hash != std::string::npos) {
        out.remark = sanitizeAscii(urlDecode(rest.substr(hash + 1)));
        rest = rest.substr(0, hash);
    }

    size_t qpos = rest.find('?');
    if (qpos != std::string::npos) {
        std::string qs = rest.substr(qpos + 1);
        rest = rest.substr(0, qpos);
        std::stringstream ss(qs);
        std::string kv;
        while (std::getline(ss, kv, '&')) {
            size_t eq = kv.find('=');
            if (eq != std::string::npos) {
                std::string k = kv.substr(0, eq);
                std::transform(k.begin(), k.end(), k.begin(), ::tolower);
                out.q[k] = urlDecode(kv.substr(eq + 1));
            }
        }
    }

    if (scheme == "ss") {
        out.proto = "SS";
        size_t at = rest.find('@');
        if (at != std::string::npos) {
            std::string creds = base64Decode(rest.substr(0, at));
            if (creds.find(':') == std::string::npos) creds = rest.substr(0, at);
            size_t c = creds.find(':');
            if (c == std::string::npos) return false;
            out.q["method"] = creds.substr(0, c);
            out.idOrPass = creds.substr(c + 1);
            if (!parseAuthority(rest.substr(at + 1), out.host, out.port)) return false;
        } else {
            std::string dec = base64Decode(rest);
            size_t at2 = dec.rfind('@');
            if (at2 == std::string::npos) return false;
            size_t c = dec.substr(0, at2).find(':');
            if (c == std::string::npos) return false;
            out.q["method"] = dec.substr(0, c);
            out.idOrPass = dec.substr(c + 1, at2 - c - 1);
            if (!parseAuthority(dec.substr(at2 + 1), out.host, out.port)) return false;
        }
        out.tag = "AEAD";
        if (out.remark.empty()) out.remark = out.host;
        return true;
    }

    size_t at = rest.find('@');
    if (at == std::string::npos) return false;
    out.idOrPass = urlDecode(rest.substr(0, at));
    if (!parseAuthority(rest.substr(at + 1), out.host, out.port)) return false;

    if (scheme == "vless") {
        out.proto = "VLESS";
        std::string sec = getQ(out, "security", "none");
        std::string net = getQ(out, "type", "tcp");
        if (sec == "reality") out.tag = "REALITY";
        else if (net == "xhttp" || net == "splithttp") out.tag = "XHTTP";
        else if (net == "ws") out.tag = "WS";
        else if (net == "grpc") out.tag = "GRPC";
        else if (sec == "tls") out.tag = "TLS";
        else out.tag = "TCP";
    } else if (scheme == "hy2" || scheme == "hysteria2") {
        out.proto = "HY2";
        out.tag = "QUIC";
    } else if (scheme == "trojan") {
        out.proto = "TROJAN";
        out.tag = "TLS";
    } else {
        return false;
    }

    if (out.remark.empty()) out.remark = out.proto + " " + out.host;
    if (out.remark.size() > 22) out.remark = out.remark.substr(0, 22);
    return !out.idOrPass.empty();
}

static std::string buildStreamJson(const Node& n) {
    if (n.proto == "HY2") {
        std::string sni = getQ(n, "sni", n.host);
        bool insec = (getQ(n, "insecure") == "1" || getQ(n, "allowinsecure") == "1");
        std::ostringstream ss;
        ss << "{\"network\":\"hysteria\",\"security\":\"tls\",\"tlsSettings\":{"
           << "\"serverName\":\"" << jsonEsc(sni) << "\",\"allowInsecure\":" << (insec ? "true" : "false")
           << "},\"hysteriaSettings\":{\"version\":2,\"auth\":\"" << jsonEsc(n.idOrPass) << "\"}}";
        return ss.str();
    }
    std::string net = getQ(n, "type", "tcp");
    if (net == "splithttp") net = "xhttp";
    std::string sec = getQ(n, "security", (n.proto == "TROJAN") ? "tls" : "none");
    std::string sni = getQ(n, "sni", getQ(n, "host", n.host));
    std::string fp = getQ(n, "fp", "chrome");

    std::ostringstream ss;
    ss << "{\"network\":\"" << jsonEsc(net) << "\",\"security\":\"" << jsonEsc(sec) << "\"";
    if (sec == "tls") {
        bool insec = (getQ(n, "allowinsecure") == "1" || getQ(n, "insecure") == "1");
        ss << ",\"tlsSettings\":{\"serverName\":\"" << jsonEsc(sni) << "\",\"fingerprint\":\"" << jsonEsc(fp)
           << "\",\"allowInsecure\":" << (insec ? "true" : "false") << "}";
    } else if (sec == "reality") {
        ss << ",\"realitySettings\":{\"serverName\":\"" << jsonEsc(sni) << "\",\"fingerprint\":\"" << jsonEsc(fp)
           << "\",\"publicKey\":\"" << jsonEsc(getQ(n, "pbk")) << "\",\"shortId\":\"" << jsonEsc(getQ(n, "sid"))
           << "\",\"spiderX\":\"" << jsonEsc(getQ(n, "spx", "/")) << "\"}";
    }
    if (net == "ws") {
        ss << ",\"wsSettings\":{\"path\":\"" << jsonEsc(getQ(n, "path", "/"))
           << "\",\"headers\":{\"Host\":\"" << jsonEsc(getQ(n, "host", sni)) << "\"}}";
    } else if (net == "xhttp") {
        ss << ",\"xhttpSettings\":{\"path\":\"" << jsonEsc(getQ(n, "path", "/"))
           << "\",\"host\":\"" << jsonEsc(getQ(n, "host", sni))
           << "\",\"mode\":\"" << jsonEsc(getQ(n, "mode", "auto")) << "\"}";
    } else if (net == "grpc") {
        ss << ",\"grpcSettings\":{\"serviceName\":\"" << jsonEsc(getQ(n, "servicename", getQ(n, "path", ""))) << "\"}";
    }
    ss << "}";
    return ss.str();
}

static std::string buildOutboundJson(const Node& n) {
    std::ostringstream ss;
    if (n.proto == "VLESS") {
        std::string flow = getQ(n, "flow");
        ss << "{\"tag\":\"proxy\",\"protocol\":\"vless\",\"settings\":{\"vnext\":[{\"address\":\"" << jsonEsc(n.host)
           << "\",\"port\":" << n.port << ",\"users\":[{\"id\":\"" << jsonEsc(n.idOrPass)
           << "\",\"encryption\":\"none\"" << (flow.empty() ? "" : ",\"flow\":\"" + jsonEsc(flow) + "\"")
           << "}]}]},\"streamSettings\":" << buildStreamJson(n) << "}";
    } else if (n.proto == "TROJAN") {
        ss << "{\"tag\":\"proxy\",\"protocol\":\"trojan\",\"settings\":{\"servers\":[{\"address\":\"" << jsonEsc(n.host)
           << "\",\"port\":" << n.port << ",\"password\":\"" << jsonEsc(n.idOrPass)
           << "\"}]},\"streamSettings\":" << buildStreamJson(n) << "}";
    } else if (n.proto == "HY2") {
        ss << "{\"tag\":\"proxy\",\"protocol\":\"hysteria\",\"settings\":{\"version\":2,\"address\":\"" << jsonEsc(n.host)
           << "\",\"port\":" << n.port << "},\"streamSettings\":" << buildStreamJson(n) << "}";
    } else if (n.proto == "VMESS") {
        ss << "{\"tag\":\"proxy\",\"protocol\":\"vmess\",\"settings\":{\"vnext\":[{\"address\":\"" << jsonEsc(n.host)
           << "\",\"port\":" << n.port << ",\"users\":[{\"id\":\"" << jsonEsc(n.idOrPass)
           << "\",\"security\":\"auto\"}]}]},\"streamSettings\":" << buildStreamJson(n) << "}";
    } else {
        ss << "{\"tag\":\"proxy\",\"protocol\":\"shadowsocks\",\"settings\":{\"servers\":[{\"address\":\"" << jsonEsc(n.host)
           << "\",\"port\":" << n.port << ",\"method\":\"" << jsonEsc(getQ(n, "method", "aes-256-gcm"))
           << "\",\"password\":\"" << jsonEsc(n.idOrPass) << "\"}]}}";
    }
    return ss.str();
}

static std::string buildXrayJson(const Node& n, bool fullSocks) {
    if (!fullSocks) {
        return "{\"log\":{\"loglevel\":\"none\"},\"outbounds\":[" + buildOutboundJson(n) + "]}";
    }
    std::ostringstream ss;
    ss << "{"
       << "\"log\":{\"loglevel\":\"warning\"},"
       << "\"stats\":{},"
       << "\"policy\":{\"levels\":{\"0\":{\"statsUserUplink\":true,\"statsUserDownlink\":true}},"
       << "\"system\":{\"statsOutboundUplink\":true,\"statsOutboundDownlink\":true}},"
       << "\"dns\":{\"servers\":["
       << "{\"address\":\"217.218.127.127\",\"domains\":[\"geosite:ir\",\"regexp:.*\\\\.ir$\"],\"skipFallback\":true},"
       << "\"1.1.1.1\"],\"queryStrategy\":\"UseIPv4\"},"
       << "\"inbounds\":[{\"tag\":\"socks-in\",\"port\":10808,\"listen\":\"127.0.0.1\",\"protocol\":\"socks\","
       << "\"settings\":{\"auth\":\"noauth\",\"udp\":true,\"userLevel\":8},"
       << "\"sniffing\":{\"enabled\":true,\"destOverride\":[\"http\",\"tls\",\"quic\"],\"routeOnly\":false}}],"
       << "\"outbounds\":[" << buildOutboundJson(n)
       << ",{\"tag\":\"direct\",\"protocol\":\"freedom\",\"settings\":{\"domainStrategy\":\"UseIPv4\"}},"
       << "{\"tag\":\"block\",\"protocol\":\"blackhole\"}],"
       << "\"routing\":{\"domainStrategy\":\"IPIfNonMatch\",\"rules\":["
       << "{\"type\":\"field\",\"ip\":[\"geoip:ir\",\"geoip:private\"],\"outboundTag\":\"direct\"},"
       << "{\"type\":\"field\",\"domain\":[\"geosite:ir\",\"regexp:.*\\\\.ir$\"],\"outboundTag\":\"direct\"}"
       << "]}}";
    return ss.str();
}

static jstring toJstring(JNIEnv* env, const std::string& utf8) {
    std::vector<jchar> utf16;
    utf16.reserve(utf8.size());
    for (size_t i = 0; i < utf8.size();) {
        uint32_t cp = 0;
        unsigned char c = (unsigned char)utf8[i];
        if (c < 0x80) { cp = c; i += 1; }
        else if ((c & 0xE0) == 0xC0 && i + 1 < utf8.size()) { cp = ((c & 0x1F) << 6) | (utf8[i + 1] & 0x3F); i += 2; }
        else if ((c & 0xF0) == 0xE0 && i + 2 < utf8.size()) { cp = ((c & 0x0F) << 12) | ((utf8[i + 1] & 0x3F) << 6) | (utf8[i + 2] & 0x3F); i += 3; }
        else if ((c & 0xF8) == 0xF0 && i + 3 < utf8.size()) { cp = ((c & 0x07) << 18) | ((utf8[i + 1] & 0x3F) << 12) | ((utf8[i + 2] & 0x3F) << 6) | (utf8[i + 3] & 0x3F); i += 4; }
        else { cp = '?'; i += 1; }
        if (cp <= 0xFFFF) utf16.push_back((jchar)cp);
        else { cp -= 0x10000; utf16.push_back((jchar)(0xD800 + (cp >> 10))); utf16.push_back((jchar)(0xDC00 + (cp & 0x3FF))); }
    }
    return env->NewString(utf16.data(), (jsize)utf16.size());
}

struct JniEnvGuard {
    JNIEnv* env = nullptr;
    bool attached = false;
    JniEnvGuard() {
        if (!g_vm) return;
        if (g_vm->GetEnv((void**)&env, JNI_VERSION_1_6) == JNI_EDETACHED) {
            if (g_vm->AttachCurrentThread(&env, nullptr) == JNI_OK) attached = true;
        }
    }
    ~JniEnvGuard() { if (attached && g_vm) g_vm->DetachCurrentThread(); }
};

static std::string jniFetchUrl(const std::string& url) {
    JniEnvGuard j;
    if (!j.env || !g_activity || !g_hostClass) return "";
    jmethodID mid = j.env->GetMethodID(g_hostClass, "fetchUrl", "(Ljava/lang/String;)Ljava/lang/String;");
    jstring jUrl = toJstring(j.env, url);
    jstring jRes = (jstring)j.env->CallObjectMethod(g_activity, mid, jUrl);
    j.env->DeleteLocalRef(jUrl);
    if (!jRes) return "";
    const char* chars = j.env->GetStringUTFChars(jRes, nullptr);
    std::string res = chars ? chars : "";
    j.env->ReleaseStringUTFChars(jRes, chars);
    j.env->DeleteLocalRef(jRes);
    return res;
}

static long jniMeasureDelay(const std::string& testJson) {
    JniEnvGuard j;
    if (!j.env || !g_activity || !g_hostClass) return -1;
    jmethodID mid = j.env->GetMethodID(g_hostClass, "measureDelayNative", "(Ljava/lang/String;)J");
    jstring jCfg = toJstring(j.env, testJson);
    jlong ms = j.env->CallLongMethod(g_activity, mid, jCfg);
    j.env->DeleteLocalRef(jCfg);
    return (long)ms;
}

static void jniStartOrSwitchVpn(const std::string& fullJson, const std::string& label, bool isSwitch) {
    JniEnvGuard j;
    if (!j.env || !g_activity || !g_hostClass) return;
    const char* mname = isSwitch ? "switchVpnConfig" : "requestStartVpn";
    jmethodID mid = j.env->GetMethodID(g_hostClass, mname, "(Ljava/lang/String;Ljava/lang/String;)V");
    jstring jCfg = toJstring(j.env, fullJson);
    jstring jLbl = toJstring(j.env, label);
    j.env->CallVoidMethod(g_activity, mid, jCfg, jLbl);
    j.env->DeleteLocalRef(jCfg);
    j.env->DeleteLocalRef(jLbl);
}

static void jniStopVpn() {
    JniEnvGuard j;
    if (!j.env || !g_activity || !g_hostClass) return;
    jmethodID mid = j.env->GetMethodID(g_hostClass, "requestStopVpn", "()V");
    j.env->CallVoidMethod(g_activity, mid);
}

static void jniCopyClipboard(const std::string& text) {
    JniEnvGuard j;
    if (!j.env || !g_activity || !g_hostClass) return;
    jmethodID mid = j.env->GetMethodID(g_hostClass, "copyToClipboard", "(Ljava/lang/String;)V");
    jstring jTxt = toJstring(j.env, text);
    j.env->CallVoidMethod(g_activity, mid, jTxt);
    j.env->DeleteLocalRef(jTxt);
}

static std::string jniFilesPath() {
    JniEnvGuard j;
    if (!j.env || !g_activity || !g_hostClass) return "";
    jmethodID mid = j.env->GetMethodID(g_hostClass, "getFilesPath", "()Ljava/lang/String;");
    jstring jRes = (jstring)j.env->CallObjectMethod(g_activity, mid);
    if (!jRes) return "";
    const char* c = j.env->GetStringUTFChars(jRes, nullptr);
    std::string out = c ? c : "";
    j.env->ReleaseStringUTFChars(jRes, c);
    j.env->DeleteLocalRef(jRes);
    return out;
}

static int tcpProbeMs(const std::string& host, int port, int timeoutMs) {
    struct addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    char portStr[16];
    snprintf(portStr, sizeof(portStr), "%d", port);
    struct addrinfo* res = nullptr;
    if (getaddrinfo(host.c_str(), portStr, &hints, &res) != 0 || !res) return 9999;

    int best = 9999;
    auto t0 = std::chrono::steady_clock::now();
    int fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd >= 0) {
        int flags = fcntl(fd, F_GETFL, 0);
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);
        int rc = connect(fd, res->ai_addr, res->ai_addrlen);
        if (rc == 0) best = 1;
        else if (errno == EINPROGRESS) {
            struct pollfd pfd{ fd, POLLOUT, 0 };
            if (poll(&pfd, 1, timeoutMs) > 0 && (pfd.revents & POLLOUT)) {
                int err = 0; socklen_t len = sizeof(err);
                if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) == 0 && err == 0) {
                    auto dt = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - t0).count();
                    best = std::max(1, (int)dt);
                }
            }
        }
        close(fd);
    }
    freeaddrinfo(res);
    return best;
}

static void connectIndex(int idx, bool isSwitch) {
    Node target;
    {
        std::lock_guard<std::mutex> lk(g_stateMtx);
        if (idx < 0 || idx >= (int)g_nodes.size()) return;
        g_activeIdx = idx;
        target = g_nodes[idx];
        g_vpnState = VpnState::Connecting;
        g_statusMsg = "Connecting to " + target.remark;
    }
    std::string lbl = target.remark + " (" + std::to_string(target.delayMs < 9999 ? target.delayMs : 0) + "ms)";
    jniStartOrSwitchVpn(buildXrayJson(target, true), lbl, isSwitch);
}

static void syncAndProbeAsync(bool autoConnectAfter) {
    if (g_isSyncing.exchange(true)) return;
    std::thread([autoConnectAfter]() {
        {
            std::lock_guard<std::mutex> lk(g_stateMtx);
            g_statusMsg = "Fetching server list...";
        }
        std::string repo = SHAHAB_REPO;
        std::string urls[2] = {
            "https://cdn.jsdelivr.net/gh/" + repo + "@main/dist/nodes.txt",
            "https://raw.githubusercontent.com/" + repo + "/main/dist/nodes.txt"
        };
        std::string payload;
        for (const auto& u : urls) { payload = jniFetchUrl(u); if (!payload.empty()) break; }
        std::string cacheFile = jniFilesPath() + "/nodes_cache.txt";
        if (!payload.empty()) { std::ofstream ofs(cacheFile); ofs << payload; }
        else {
            std::ifstream ifs(cacheFile);
            if (ifs.good()) { std::ostringstream ss; ss << ifs.rdbuf(); payload = ss.str(); }
        }
        std::vector<Node> parsed;
        std::stringstream ss(payload);
        std::string line;
        while (std::getline(ss, line)) {
            Node n;
            if (parseNodeUri(line, n)) parsed.push_back(std::move(n));
            if (parsed.size() >= 90) break;
        }
        if (parsed.empty()) {
            std::lock_guard<std::mutex> lk(g_stateMtx);
            g_statusMsg = "No servers reachable";
            g_isSyncing = false;
            return;
        }

        g_isProbing = true;
        g_probedCount = 0;
        g_probeTotal = (int)parsed.size();
        {
            std::lock_guard<std::mutex> lk(g_stateMtx);
            g_nodes = parsed;
            g_statusMsg = "Fast checking servers...";
        }

        std::atomic<size_t> c1{0};
        std::vector<std::thread> w1;
        for (int t = 0; t < std::min(32, (int)parsed.size()); ++t) {
            w1.emplace_back([&]() {
                while (true) {
                    size_t i = c1.fetch_add(1);
                    if (i >= parsed.size()) break;
                    parsed[i].tcpMs = (parsed[i].proto == "HY2") ? 80 : tcpProbeMs(parsed[i].host, parsed[i].port, 900);
                    g_probedCount.fetch_add(1);
                }
            });
        }
        for (auto& w : w1) w.join();

        std::sort(parsed.begin(), parsed.end(), [](const Node& a, const Node& b) { return a.tcpMs < b.tcpMs; });

        int topN = 0;
        for (const auto& n : parsed) if (n.tcpMs < 9999 && topN < 18) ++topN;
        if (topN == 0) topN = std::min(10, (int)parsed.size());

        g_probedCount = 0;
        g_probeTotal = topN;
        {
            std::lock_guard<std::mutex> lk(g_stateMtx);
            g_nodes = parsed;
            g_statusMsg = "Testing top " + std::to_string(topN) + " speeds...";
        }

        std::atomic<int> c2{0};
        std::vector<std::thread> w2;
        for (int t = 0; t < std::min(12, topN); ++t) {
            w2.emplace_back([&]() {
                while (true) {
                    int i = c2.fetch_add(1);
                    if (i >= topN) break;
                    long d = jniMeasureDelay(buildXrayJson(parsed[i], false));
                    parsed[i].tested = true;
                    parsed[i].delayMs = (d > 0 && d < 4500) ? (int)d : 9999;
                    g_probedCount.fetch_add(1);
                }
            });
        }
        for (auto& w : w2) w.join();

        std::sort(parsed.begin(), parsed.end(), [](const Node& a, const Node& b) {
            if (a.delayMs != b.delayMs) return a.delayMs < b.delayMs;
            return a.tcpMs < b.tcpMs;
        });

        bool hasHealthy = false;
        {
            std::lock_guard<std::mutex> lk(g_stateMtx);
            g_nodes = parsed;
            if (!g_nodes.empty() && g_nodes[0].delayMs < 9999) {
                g_activeIdx = 0;
                hasHealthy = true;
                if (!autoConnectAfter) g_statusMsg = "Best server ready (" + std::to_string(g_nodes[0].delayMs) + " ms)";
            } else {
                g_statusMsg = "No working server found";
            }
        }
        g_isProbing = false;
        g_isSyncing = false;
        if (autoConnectAfter && hasHealthy) connectIndex(0, false);
    }).detach();
}

extern "C" JNIEXPORT void JNICALL
Java_ir_shahab_stealth_ShahabHost_onNativeShake(JNIEnv*, jclass) {
    std::thread([]() {
        int nextIdx = -1;
        {
            std::lock_guard<std::mutex> lk(g_stateMtx);
            if (g_vpnState != VpnState::Connected || g_nodes.empty()) return;
            int n = (int)g_nodes.size();
            for (int step = 1; step <= n; ++step) {
                int cand = (g_activeIdx + step) % n;
                if (g_nodes[cand].delayMs < 9999) { nextIdx = cand; break; }
            }
            if (nextIdx == -1) nextIdx = (g_activeIdx + 1) % n;
        }
        if (nextIdx >= 0) connectIndex(nextIdx, true);
    }).detach();
}

extern "C" JNIEXPORT void JNICALL
Java_ir_shahab_stealth_ShahabHost_onNativeVpnState(JNIEnv* env, jclass, jint state, jstring info) {
    const char* c = info ? env->GetStringUTFChars(info, nullptr) : "";
    std::string msg = c ? sanitizeAscii(c) : "";
    if (info && c) env->ReleaseStringUTFChars(info, c);
    std::lock_guard<std::mutex> lk(g_stateMtx);
    g_vpnState = static_cast<VpnState>(state);
    if (!msg.empty()) g_statusMsg = msg;
    if (g_vpnState == VpnState::Idle) { g_rxRate = 0; g_txRate = 0; }
}

extern "C" JNIEXPORT void JNICALL
Java_ir_shahab_stealth_ShahabHost_onNativeTraffic(JNIEnv*, jclass, jlong rxRate, jlong txRate) {
    g_rxRate = rxRate;
    g_txRate = txRate;
}

// -------------------- Bold, Readable, Minimalist UI --------------------
static std::string fmtRate(int64_t bps) {
    char buf[32];
    if (bps >= 1048576) snprintf(buf, sizeof(buf), "%.1f MB/s", bps / 1048576.0);
    else snprintf(buf, sizeof(buf), "%.0f KB/s", bps / 1024.0);
    return buf;
}

static void drawTxt(ImDrawList* dl, ImFont* f, ImVec2 p, ImU32 c, const char* s) {
    dl->AddText(f ? f : ImGui::GetFont(), f ? f->FontSize : ImGui::GetFontSize(), p, c, s);
}

static ImVec2 szTxt(ImFont* f, const char* s) {
    return f ? f->CalcTextSizeA(f->FontSize, FLT_MAX, 0.0f, s) : ImGui::CalcTextSize(s);
}

static void drawBars(ImDrawList* dl, ImVec2 bl, int delayMs, bool tested, float dp) {
    int bars = 0; ImU32 col = Pal::TEXT_SEC;
    if (tested && delayMs < 9999) {
        if (delayMs < 250) { bars = 4; col = Pal::GREEN; }
        else if (delayMs < 550) { bars = 3; col = Pal::GREEN; }
        else if (delayMs < 1000) { bars = 2; col = Pal::AMBER; }
        else { bars = 1; col = Pal::RED; }
    }
    float bw = 4.0f * dp, gap = 3.0f * dp;
    for (int i = 0; i < 4; ++i) {
        float bh = (6.0f + i * 4.0f) * dp;
        ImVec2 p0(bl.x + i * (bw + gap), bl.y - bh);
        dl->AddRectFilled(p0, ImVec2(p0.x + bw, bl.y), (i < bars) ? col : IM_COL32(60, 68, 86, 255), 2.0f * dp);
    }
}

static void renderShahabUI() {
    ImGuiIO& io = ImGui::GetIO();
    float W = io.DisplaySize.x, H = io.DisplaySize.y;
    float dp = g_dp; // Full native Android dp-to-px scale!
    float dt = clampf(io.DeltaTime, 0.001f, 0.05f);
    if (g_copyTimer > 0.0f) g_copyTimer = std::max(0.0f, g_copyTimer - dt);

    VpnState st;
    std::string status;
    std::vector<Node> nodes;
    int activeIdx;
    {
        std::lock_guard<std::mutex> lk(g_stateMtx);
        st = g_vpnState; status = g_statusMsg;
        nodes = g_nodes; activeIdx = g_activeIdx;
    }

    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(W, H));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, Pal::BG);
    ImGui::Begin("##ShahabMain", nullptr,
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    float pad = 22.0f * dp;
    float topY = 44.0f * dp;

    // Header: SHAHAB + IR BYPASS badge
    drawTxt(dl, g_fTitle, ImVec2(pad, topY), Pal::TEXT_PRI, "SHAHAB");
    const char* irTxt = "IR DIRECT ON";
    ImVec2 irSz = szTxt(g_fMicro, irTxt);
    float pPadX = 12.0f * dp, pPadY = 6.0f * dp;
    ImVec2 pillTL(W - pad - irSz.x - pPadX * 2, topY - 2 * dp);
    ImVec2 pillBR(W - pad, topY - 2 * dp + irSz.y + pPadY * 2);
    dl->AddRectFilled(pillTL, pillBR, Pal::GREEN_BG, 20.0f * dp);
    drawTxt(dl, g_fMicro, ImVec2(pillTL.x + pPadX, pillTL.y + pPadY), Pal::GREEN, irTxt);

    float contentTop = topY + 52.0f * dp;
    float dockH = 68.0f * dp;
    float dockY = H - dockH - 28.0f * dp;
    float contentBot = dockY - 18.0f * dp;

    // ==================== TAB 0: VPN ====================
    if (g_activeTab == 0) {
        bool scanning = g_isProbing.load() || g_isSyncing.load();
        ImU32 stateCol = Pal::TEXT_SEC;
        const char* bigState = "DISCONNECTED";
        if (scanning) { stateCol = Pal::AMBER; bigState = "SCANNING"; }
        else if (st == VpnState::Connecting) { stateCol = Pal::AMBER; bigState = "CONNECTING"; }
        else if (st == VpnState::Connected) { stateCol = Pal::GREEN; bigState = "PROTECTED"; }
        else if (st == VpnState::Error) { stateCol = Pal::RED; bigState = "FAILED"; }

        // Hero Section (Clean, bold, spacious)
        float heroY = contentTop + (contentBot - contentTop) * 0.08f;
        ImVec2 bsz = szTxt(g_fHero, bigState);
        drawTxt(dl, g_fHero, ImVec2((W - bsz.x) * 0.5f, heroY), stateCol, bigState);

        char subLine[64] = "";
        if (scanning && g_probeTotal.load() > 0) {
            snprintf(subLine, sizeof(subLine), "Checking %d / %d servers...", g_probedCount.load(), g_probeTotal.load());
        } else if (st == VpnState::Connected && activeIdx >= 0 && activeIdx < (int)nodes.size()) {
            snprintf(subLine, sizeof(subLine), "Down %s   |   Up %s",
                     fmtRate(g_rxRate.load()).c_str(), fmtRate(g_txRate.load()).c_str());
        } else {
            snprintf(subLine, sizeof(subLine), "%s", status.c_str());
        }
        ImVec2 ssz = szTxt(g_fBody, subLine);
        drawTxt(dl, g_fBody, ImVec2((W - ssz.x) * 0.5f, heroY + bsz.y + 12.0f * dp), Pal::TEXT_SEC, subLine);

        // Single Clean Active Server Card
        float cardH = 114.0f * dp;
        float cardY = heroY + bsz.y + 62.0f * dp;
        dl->AddRectFilled(ImVec2(pad, cardY), ImVec2(W - pad, cardY + cardH), Pal::CARD, 20.0f * dp);
        dl->AddRect(ImVec2(pad, cardY), ImVec2(W - pad, cardY + cardH), Pal::BORDER, 20.0f * dp, 0, 1.5f);

        if (activeIdx >= 0 && activeIdx < (int)nodes.size()) {
            const Node& cur = nodes[activeIdx];
            drawTxt(dl, g_fTitle, ImVec2(pad + 18 * dp, cardY + 18 * dp), Pal::TEXT_PRI, cur.remark.c_str());

            std::string sub = cur.proto + " " + cur.tag + "  •  " + cur.host;
            if (sub.size() > 28) sub = sub.substr(0, 28);
            drawTxt(dl, g_fBody, ImVec2(pad + 18 * dp, cardY + 50 * dp), Pal::TEXT_SEC, sub.c_str());

            char pingBuf[24];
            if (cur.delayMs < 9999) snprintf(pingBuf, sizeof(pingBuf), "%d ms", cur.delayMs);
            else snprintf(pingBuf, sizeof(pingBuf), "Ready");
            ImU32 pCol = cur.delayMs < 450 ? Pal::GREEN : (cur.delayMs < 9999 ? Pal::AMBER : Pal::TEXT_SEC);
            drawTxt(dl, g_fMicro, ImVec2(pad + 18 * dp, cardY + 80 * dp), pCol, pingBuf);

            drawBars(dl, ImVec2(W - pad - 44 * dp, cardY + 56 * dp), cur.delayMs, cur.tested, dp);
        } else {
            drawTxt(dl, g_fBody, ImVec2(pad + 18 * dp, cardY + 46 * dp), Pal::TEXT_SEC, "No server selected yet");
        }

        // Thumb-Zone Controls
        float secH = 54.0f * dp;
        float priH = 66.0f * dp;
        float secY = contentBot - secH;
        float priY = secY - priH - 14.0f * dp;

        ImU32 priBg = (st == VpnState::Connected) ? Pal::GREEN : (scanning || st == VpnState::Connecting ? Pal::AMBER : Pal::TEXT_PRI);
        const char* priLbl = "CONNECT FASTEST";
        if (scanning) priLbl = "TESTING SERVERS...";
        else if (st == VpnState::Connecting) priLbl = "CONNECTING...";
        else if (st == VpnState::Connected) priLbl = "DISCONNECT";

        dl->AddRectFilled(ImVec2(pad, priY), ImVec2(W - pad, priY + priH), priBg, 18.0f * dp);
        ImVec2 plsz = szTxt(g_fTitle, priLbl);
        drawTxt(dl, g_fTitle, ImVec2((W - plsz.x) * 0.5f, priY + (priH - plsz.y) * 0.5f), Pal::BG, priLbl);
        ImGui::SetCursorScreenPos(ImVec2(pad, priY));
        if (ImGui::InvisibleButton("##MainBtn", ImVec2(W - pad * 2, priH))) {
            if (st == VpnState::Connected || st == VpnState::Connecting) jniStopVpn();
            else if (!g_isSyncing.load()) {
                if (!nodes.empty() && activeIdx >= 0 && activeIdx < (int)nodes.size() && nodes[activeIdx].delayMs < 9999)
                    connectIndex(activeIdx, false);
                else syncAndProbeAsync(true);
            }
        }

        // Secondary Row: NEXT SERVER & RE-SCAN
        float halfW = (W - pad * 2 - 12.0f * dp) * 0.5f;
        dl->AddRectFilled(ImVec2(pad, secY), ImVec2(pad + halfW, secY + secH), Pal::CARD_ALT, 16.0f * dp);
        ImVec2 nsz = szTxt(g_fBody, "NEXT SERVER");
        drawTxt(dl, g_fBody, ImVec2(pad + (halfW - nsz.x) * 0.5f, secY + (secH - nsz.y) * 0.5f), Pal::BLUE, "NEXT SERVER");
        ImGui::SetCursorScreenPos(ImVec2(pad, secY));
        if (ImGui::InvisibleButton("##NextBtn", ImVec2(halfW, secH)) && !nodes.empty()) {
            connectIndex((activeIdx + 1) % (int)nodes.size(), st == VpnState::Connected);
        }

        float rx2 = pad + halfW + 12.0f * dp;
        dl->AddRectFilled(ImVec2(rx2, secY), ImVec2(rx2 + halfW, secY + secH), Pal::CARD_ALT, 16.0f * dp);
        const char* rTxt = scanning ? "SCANNING..." : "FAST RE-SCAN";
        ImVec2 rsz = szTxt(g_fBody, rTxt);
        drawTxt(dl, g_fBody, ImVec2(rx2 + (halfW - rsz.x) * 0.5f, secY + (secH - rsz.y) * 0.5f), Pal::TEXT_PRI, rTxt);
        ImGui::SetCursorScreenPos(ImVec2(rx2, secY));
        if (ImGui::InvisibleButton("##ScanBtn", ImVec2(halfW, secH))) syncAndProbeAsync(false);
    }
    // ==================== TAB 1: SERVERS ====================
    else if (g_activeTab == 1) {
        float rowH = 78.0f * dp, rowGap = 12.0f * dp;
        float viewH = contentBot - contentTop;
        float totalH = nodes.empty() ? 0.0f : nodes.size() * (rowH + rowGap) - rowGap;
        float maxScroll = std::max(0.0f, totalH - viewH);

        ImVec2 mpos = io.MousePos;
        bool inList = (mpos.x >= pad && mpos.x <= W - pad && mpos.y >= contentTop && mpos.y <= contentBot);
        if (ImGui::IsMouseClicked(0) && inList) { g_draggingList = true; g_dragMoved = false; g_dragStart = mpos; g_nodesScrollVel = 0.0f; }
        int tappedIdx = -1;
        if (g_draggingList && ImGui::IsMouseDown(0)) {
            if (fabsf(mpos.y - g_dragStart.y) > 10.0f * dp) g_dragMoved = true;
            if (g_dragMoved) { g_nodesScrollY -= io.MouseDelta.y; g_nodesScrollVel = -io.MouseDelta.y / dt; }
        }
        if (g_draggingList && ImGui::IsMouseReleased(0)) {
            if (!g_dragMoved && inList) {
                int row = (int)(((mpos.y - contentTop) + g_nodesScrollY) / (rowH + rowGap));
                if (row >= 0 && row < (int)nodes.size()) tappedIdx = row;
            }
            g_draggingList = false;
        }
        if (!g_draggingList) { g_nodesScrollY += g_nodesScrollVel * dt; g_nodesScrollVel *= powf(0.03f, dt); }
        g_nodesScrollY = clampf(g_nodesScrollY, 0.0f, maxScroll);

        dl->PushClipRect(ImVec2(pad - 4, contentTop), ImVec2(W - pad + 4, contentBot), true);
        if (nodes.empty()) {
            const char* em = "No servers loaded yet. Tap Fast Re-scan.";
            ImVec2 esz = szTxt(g_fBody, em);
            drawTxt(dl, g_fBody, ImVec2((W - esz.x) * 0.5f, contentTop + viewH * 0.45f), Pal::TEXT_SEC, em);
        } else {
            for (int i = 0; i < (int)nodes.size(); ++i) {
                float y0 = contentTop + i * (rowH + rowGap) - g_nodesScrollY;
                if (y0 + rowH < contentTop || y0 > contentBot) continue;
                const Node& n = nodes[i];
                bool isCur = (i == activeIdx);
                dl->AddRectFilled(ImVec2(pad, y0), ImVec2(W - pad, y0 + rowH), isCur ? Pal::CARD_ALT : Pal::CARD, 18.0f * dp);
                dl->AddRect(ImVec2(pad, y0), ImVec2(W - pad, y0 + rowH), isCur ? Pal::GREEN : Pal::BORDER, 18.0f * dp, 0, isCur ? 2.5f : 1.2f);

                drawTxt(dl, g_fTitle, ImVec2(pad + 16 * dp, y0 + 14 * dp), Pal::TEXT_PRI, n.remark.c_str());
                std::string meta = n.proto + " " + n.tag + " • " + n.host;
                if (meta.size() > 28) meta = meta.substr(0, 28);
                drawTxt(dl, g_fMicro, ImVec2(pad + 16 * dp, y0 + 46 * dp), Pal::TEXT_SEC, meta.c_str());

                char ms[16];
                if (!n.tested) snprintf(ms, sizeof(ms), n.tcpMs < 9999 ? "~%dms" : "...", n.tcpMs);
                else if (n.delayMs >= 9999) snprintf(ms, sizeof(ms), "OFF");
                else snprintf(ms, sizeof(ms), "%d ms", n.delayMs);
                ImU32 mcol = !n.tested ? Pal::TEXT_SEC : (n.delayMs < 450 ? Pal::GREEN : (n.delayMs < 9999 ? Pal::AMBER : Pal::RED));
                ImVec2 msz = szTxt(g_fBody, ms);
                drawTxt(dl, g_fBody, ImVec2(W - pad - msz.x - 16 * dp, y0 + (rowH - msz.y) * 0.5f), mcol, ms);
            }
        }
        dl->PopClipRect();
        if (tappedIdx >= 0) { connectIndex(tappedIdx, st == VpnState::Connected); g_activeTab = 0; }
    }
    // ==================== TAB 2: QR SHARE ====================
    else if (g_activeTab == 2) {
        if (activeIdx >= 0 && activeIdx < (int)nodes.size()) {
            const Node& cur = nodes[activeIdx];
            qrcodegen::QrCode qr = qrcodegen::QrCode::encodeText(cur.rawUri.c_str(), qrcodegen::QrCode::Ecc::MEDIUM);
            int qSz = qr.getSize();
            float qrBox = std::min(W - pad * 2.5f, (contentBot - contentTop) * 0.56f);
            float quiet = 16.0f * dp;
            float cell = (qrBox - quiet * 2.0f) / (float)qSz;
            ImVec2 qTL((W - qrBox) * 0.5f, contentTop + 20.0f * dp), qBR(qTL.x + qrBox, qTL.y + qrBox);
            dl->AddRectFilled(qTL, qBR, IM_COL32(250, 252, 255, 255), 22.0f * dp);
            for (int y = 0; y < qSz; ++y)
                for (int x = 0; x < qSz; ++x)
                    if (qr.getModule(x, y)) {
                        ImVec2 m0(qTL.x + quiet + x * cell, qTL.y + quiet + y * cell);
                        dl->AddRectFilled(m0, ImVec2(m0.x + cell + 0.5f, m0.y + cell + 0.5f), Pal::BG);
                    }

            ImVec2 rsz = szTxt(g_fTitle, cur.remark.c_str());
            drawTxt(dl, g_fTitle, ImVec2((W - rsz.x) * 0.5f, qBR.y + 24 * dp), Pal::TEXT_PRI, cur.remark.c_str());

            float btnH = 60.0f * dp, btnY = contentBot - btnH - 12 * dp;
            dl->AddRectFilled(ImVec2(pad, btnY), ImVec2(W - pad, btnY + btnH), (g_copyTimer > 0.0f) ? Pal::GREEN : Pal::TEXT_PRI, 18.0f * dp);
            const char* cTxt = (g_copyTimer > 0.0f) ? "COPIED!" : "COPY SERVER LINK";
            ImVec2 ctsz = szTxt(g_fTitle, cTxt);
            drawTxt(dl, g_fTitle, ImVec2((W - ctsz.x) * 0.5f, btnY + (btnH - ctsz.y) * 0.5f), Pal::BG, cTxt);
            ImGui::SetCursorScreenPos(ImVec2(pad, btnY));
            if (ImGui::InvisibleButton("##CopyUri", ImVec2(W - pad * 2, btnH))) { jniCopyClipboard(cur.rawUri); g_copyTimer = 2.0f; }
        } else {
            const char* em = "Connect first to share best server QR";
            ImVec2 esz = szTxt(g_fBody, em);
            drawTxt(dl, g_fBody, ImVec2((W - esz.x) * 0.5f, H * 0.45f), Pal::TEXT_SEC, em);
        }
    }

    // ==================== Bottom Navigation Bar ====================
    dl->AddRectFilled(ImVec2(pad, dockY), ImVec2(W - pad, dockY + dockH), Pal::CARD, 22.0f * dp);
    dl->AddRect(ImVec2(pad, dockY), ImVec2(W - pad, dockY + dockH), Pal::BORDER, 22.0f * dp, 0, 1.2f);
    const char* tabs[3] = { "VPN", "SERVERS", "QR" };
    float tabW = (W - pad * 2) / 3.0f;
    for (int i = 0; i < 3; ++i) {
        float tx = pad + i * tabW;
        bool sel = (g_activeTab == i);
        if (sel) dl->AddRectFilled(ImVec2(tx + 6 * dp, dockY + 6 * dp), ImVec2(tx + tabW - 6 * dp, dockY + dockH - 6 * dp), Pal::CARD_ALT, 16.0f * dp);
        ImVec2 lsz = szTxt(g_fBody, tabs[i]);
        drawTxt(dl, g_fBody, ImVec2(tx + (tabW - lsz.x) * 0.5f, dockY + (dockH - lsz.y) * 0.5f), sel ? Pal::GREEN : Pal::TEXT_SEC, tabs[i]);
        ImGui::SetCursorScreenPos(ImVec2(tx, dockY));
        ImGui::PushID(300 + i);
        if (ImGui::InvisibleButton("##Tab", ImVec2(tabW, dockH))) g_activeTab = i;
        ImGui::PopID();
    }

    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

static ImFont* loadAssetFont(AAssetManager* am, const char* filename, float pxSize) {
    AAsset* a = AAssetManager_open(am, filename, AASSET_MODE_BUFFER);
    if (!a) return nullptr;
    size_t len = (size_t)AAsset_getLength(a);
    void* buf = IM_ALLOC(len);
    AAsset_read(a, buf, len);
    AAsset_close(a);
    return ImGui::GetIO().Fonts->AddFontFromMemoryTTF(buf, (int)len, pxSize);
}

static void initGraphics(struct android_app* app) {
    if (g_initialized) return;
    g_eglDisplay = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    eglInitialize(g_eglDisplay, nullptr, nullptr);
    const EGLint msaaAttribs[] = {
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_BLUE_SIZE, 8, EGL_GREEN_SIZE, 8,
        EGL_RED_SIZE, 8, EGL_DEPTH_SIZE, 16, EGL_SAMPLE_BUFFERS, 1, EGL_SAMPLES, 4, EGL_NONE
    };
    const EGLint stdAttribs[] = {
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_BLUE_SIZE, 8, EGL_GREEN_SIZE, 8,
        EGL_RED_SIZE, 8, EGL_DEPTH_SIZE, 16, EGL_NONE
    };
    EGLConfig cfg; EGLint numCfg = 0;
    eglChooseConfig(g_eglDisplay, msaaAttribs, &cfg, 1, &numCfg);
    if (numCfg == 0) eglChooseConfig(g_eglDisplay, stdAttribs, &cfg, 1, &numCfg);
    EGLint fmt; eglGetConfigAttrib(g_eglDisplay, cfg, EGL_NATIVE_VISUAL_ID, &fmt);
    ANativeWindow_setBuffersGeometry(app->window, 0, 0, fmt);

    g_eglSurface = eglCreateWindowSurface(g_eglDisplay, cfg, app->window, nullptr);
    const EGLint ctxAttribs[] = { EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE };
    g_eglContext = eglCreateContext(g_eglDisplay, cfg, EGL_NO_CONTEXT, ctxAttribs);
    eglMakeCurrent(g_eglDisplay, g_eglSurface, g_eglSurface, g_eglContext);
    eglSwapInterval(g_eglDisplay, 1);

    int32_t density = AConfiguration_getDensity(app->config);
    g_dp = clampf(density / 160.0f, 1.8f, 4.0f);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    ImGui::GetStyle().AntiAliasedLines = true;
    ImGui::GetStyle().AntiAliasedFill = true;

    AAssetManager* am = app->activity->assetManager;
    g_fBody  = loadAssetFont(am, "font.ttf", 15.5f * g_dp);
    g_fHero  = loadAssetFont(am, "font_bold.ttf", 34.0f * g_dp);
    g_fTitle = loadAssetFont(am, "font_bold.ttf", 20.5f * g_dp);
    g_fMicro = loadAssetFont(am, "font_bold.ttf", 12.5f * g_dp);
    if (!g_fBody) { ImFontConfig fc; fc.SizePixels = 16.0f * g_dp; g_fBody = io.Fonts->AddFontDefault(&fc); }
    if (!g_fHero)  g_fHero  = g_fBody;
    if (!g_fTitle) g_fTitle = g_fBody;
    if (!g_fMicro) g_fMicro = g_fBody;

    ImGui_ImplAndroid_Init(app->window);
    ImGui_ImplOpenGL3_Init("#version 300 es");
    g_initialized = true;
}

static void shutdownGraphics() {
    if (!g_initialized) return;
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplAndroid_Shutdown();
    ImGui::DestroyContext();
    g_fHero = g_fTitle = g_fBody = g_fMicro = nullptr;
    if (g_eglDisplay != EGL_NO_DISPLAY) {
        eglMakeCurrent(g_eglDisplay, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (g_eglContext != EGL_NO_CONTEXT) eglDestroyContext(g_eglDisplay, g_eglContext);
        if (g_eglSurface != EGL_NO_SURFACE) eglDestroySurface(g_eglDisplay, g_eglSurface);
        eglTerminate(g_eglDisplay);
    }
    g_eglDisplay = EGL_NO_DISPLAY; g_eglContext = EGL_NO_CONTEXT; g_eglSurface = EGL_NO_SURFACE;
    g_initialized = false;
}

static void onAppCmd(struct android_app* app, int32_t cmd) {
    if (cmd == APP_CMD_INIT_WINDOW && app->window) initGraphics(app);
    else if (cmd == APP_CMD_TERM_WINDOW) shutdownGraphics();
}

static int32_t onInputEvent(struct android_app*, AInputEvent* ev) {
    return ImGui_ImplAndroid_HandleInputEvent(ev);
}

void android_main(struct android_app* app) {
    g_vm = app->activity->vm;
    {
        JniEnvGuard j;
        if (j.env) {
            g_activity = j.env->NewGlobalRef(app->activity->clazz);
            jclass localCls = j.env->GetObjectClass(app->activity->clazz);
            g_hostClass = (jclass)j.env->NewGlobalRef(localCls);
            j.env->DeleteLocalRef(localCls);
        }
    }
    app->onAppCmd = onAppCmd;
    app->onInputEvent = onInputEvent;
    syncAndProbeAsync(false);

    while (true) {
        int events;
        struct android_poll_source* src;
        while (ALooper_pollOnce(g_initialized ? 0 : -1, nullptr, &events, (void**)&src) >= 0) {
            if (src) src->process(app, src);
            if (app->destroyRequested) { shutdownGraphics(); return; }
        }
        if (!g_initialized) continue;

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplAndroid_NewFrame();
        ImGui::NewFrame();
        renderShahabUI();
        ImGui::Render();

        ImGuiIO& io = ImGui::GetIO();
        glViewport(0, 0, (int)io.DisplaySize.x, (int)io.DisplaySize.y);
        glClearColor(0.039f, 0.047f, 0.063f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        eglSwapBuffers(g_eglDisplay, g_eglSurface);
    }
}
