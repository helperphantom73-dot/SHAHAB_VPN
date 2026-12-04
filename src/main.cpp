// SHAHAB // OBSIDIAN TELEMETRY ENGINE
// Studio-Grade C++17 Android NativeActivity (OpenGL ES 3 + 4x MSAA + Dear ImGui + Nayuki QR + Xray JNI)

#include "imgui.h"
#include "imgui_impl_android.h"
#include "imgui_impl_opengl3.h"
#include "qrcodegen.hpp"

#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <android/asset_manager.h>
#include <android/configuration.h>
#include <android/log.h>
#include <android_native_app_glue.h>
#include <jni.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <deque>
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

// -------------------- Studio Color System --------------------
namespace Pal {
    constexpr ImU32 VOID_TOP     = IM_COL32(7, 8, 11, 255);
    constexpr ImU32 VOID_BOT     = IM_COL32(4, 5, 8, 255);
    constexpr ImU32 SURF_1       = IM_COL32(16, 18, 25, 242);
    constexpr ImU32 SURF_2       = IM_COL32(23, 27, 37, 248);
    constexpr ImU32 RIM_LIGHT    = IM_COL32(255, 255, 255, 24);
    constexpr ImU32 BORDER_DIM   = IM_COL32(255, 255, 255, 14);
    constexpr ImU32 SHADOW_COL   = IM_COL32(0, 0, 0, 110);

    constexpr ImU32 ALABASTER    = IM_COL32(242, 245, 250, 255);
    constexpr ImU32 SLATE        = IM_COL32(124, 134, 156, 255);
    constexpr ImU32 SLATE_DIM    = IM_COL32(72, 80, 98, 255);

    constexpr ImU32 EMERALD      = IM_COL32(18, 229, 155, 255);
    constexpr ImU32 EMERALD_DARK = IM_COL32(9, 44, 33, 255);
    constexpr ImU32 AMBER        = IM_COL32(245, 176, 37, 255);
    constexpr ImU32 AMBER_DARK   = IM_COL32(48, 34, 10, 255);
    constexpr ImU32 ICE_CYAN     = IM_COL32(76, 201, 240, 255);
    constexpr ImU32 ROSE         = IM_COL32(255, 71, 111, 255);
}

// -------------------- Models --------------------
struct Node {
    std::string rawUri;
    std::string proto;     // VLESS, HY2, TROJAN, VMESS, SS
    std::string tag;       // REALITY, XHTTP, WS, GRPC, QUIC, TLS, RAW
    std::string host;
    int port = 443;
    std::string idOrPass;
    std::string remark;
    std::map<std::string, std::string> q;
    int delayMs = 9999;
    bool tested = false;
};

enum class VpnState : int { Idle = 0, Connecting = 1, Connected = 2, Error = 3 };

// -------------------- Global State --------------------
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
static std::string g_statusMsg = "STANDBY • TAP TO SYNC";
static std::atomic<bool> g_isSyncing{false};
static std::atomic<bool> g_isProbing{false};
static std::atomic<int> g_probedCount{0};
static std::atomic<int> g_probeTotal{0};
static std::atomic<int64_t> g_rxRate{0};
static std::atomic<int64_t> g_txRate{0};
static std::deque<float> g_rxHist(40, 0.0f);
static std::deque<float> g_txHist(40, 0.0f);

// Smooth animation & gesture state
static int g_activeTab = 0;         // 0=CORE, 1=NODES, 2=SHARE
static int g_nodeFilter = 0;        // 0=ALL, 1=REALITY, 2=HY2, 3=FAST
static float g_tabPillPos = 0.0f;
static float g_connectBlend = 0.0f; // 0..1 smooth state blend
static float g_probeBlend = 0.0f;   // 0..1 smooth probe blend
static float g_shakeWave = 0.0f;    // 0..1 shockwave
static float g_copyTimer = 0.0f;
static float g_nodesScrollY = 0.0f;
static float g_nodesScrollVel = 0.0f;
static ImVec2 g_dragStart(0, 0);
static bool g_draggingList = false;
static bool g_dragMoved = false;

// -------------------- Color & Math Helpers --------------------
static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
static float lerpf(float a, float b, float t) { return a + (b - a) * t; }

static ImU32 withAlpha(ImU32 col, uint8_t a) {
    return (col & 0x00FFFFFF) | (uint32_t(a) << 24);
}

static ImU32 lerpColor(ImU32 c1, ImU32 c2, float t) {
    t = clampf(t, 0.0f, 1.0f);
    int r = (int)lerpf((c1 >> 0) & 0xFF, (c2 >> 0) & 0xFF, t);
    int g = (int)lerpf((c1 >> 8) & 0xFF, (c2 >> 8) & 0xFF, t);
    int b = (int)lerpf((c1 >> 16) & 0xFF, (c2 >> 16) & 0xFF, t);
    int a = (int)lerpf((c1 >> 24) & 0xFF, (c2 >> 24) & 0xFF, t);
    return IM_COL32(r, g, b, a);
}

// -------------------- String & URI Parsers --------------------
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
        } else if (in[i] == '+') {
            out.push_back(' ');
            continue;
        }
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
        if (valb >= 0) {
            out.push_back(char((val >> valb) & 0xFF));
            valb -= 8;
        }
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
            default: if (c >= 0x20) o.push_back((char)c);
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
        } else {
            host = auth;
            port = 443;
        }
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
        out.remark = jsonGetStr(dec, "ps");
        out.q["type"] = jsonGetStr(dec, "net");
        out.q["security"] = jsonGetStr(dec, "tls");
        out.q["host"] = jsonGetStr(dec, "host");
        out.q["path"] = jsonGetStr(dec, "path");
        out.q["sni"] = jsonGetStr(dec, "sni");
        out.q["fp"] = jsonGetStr(dec, "fp");
        out.tag = (out.q["security"] == "tls") ? "TLS" : "RAW";
        if (out.remark.empty()) out.remark = out.host;
        return !out.host.empty() && out.port > 0 && !out.idOrPass.empty();
    }

    size_t hash = rest.find('#');
    if (hash != std::string::npos) {
        out.remark = urlDecode(rest.substr(hash + 1));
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
        else out.tag = "RAW";
    } else if (scheme == "hy2" || scheme == "hysteria2") {
        out.proto = "HY2";
        out.tag = "QUIC";
    } else if (scheme == "trojan") {
        out.proto = "TROJAN";
        out.tag = "TLS";
    } else {
        return false;
    }

    if (out.remark.empty()) out.remark = out.host;
    if (out.remark.size() > 26) out.remark = out.remark.substr(0, 26);
    return !out.idOrPass.empty();
}

// -------------------- Xray JSON Builder --------------------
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
        std::string path = getQ(n, "path", "/");
        std::string host = getQ(n, "host", sni);
        ss << ",\"wsSettings\":{\"path\":\"" << jsonEsc(path) << "\",\"headers\":{\"Host\":\"" << jsonEsc(host) << "\"}}";
    } else if (net == "xhttp") {
        std::string path = getQ(n, "path", "/");
        std::string host = getQ(n, "host", sni);
        std::string mode = getQ(n, "mode", "auto");
        ss << ",\"xhttpSettings\":{\"path\":\"" << jsonEsc(path) << "\",\"host\":\"" << jsonEsc(host)
           << "\",\"mode\":\"" << jsonEsc(mode) << "\"}";
    } else if (net == "grpc") {
        std::string svc = getQ(n, "servicename", getQ(n, "path", ""));
        ss << ",\"grpcSettings\":{\"serviceName\":\"" << jsonEsc(svc) << "\"}";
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

static std::string buildXrayJson(const Node& n, bool fullTun) {
    if (!fullTun) {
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
       << "\"inbounds\":[{\"tag\":\"tun-in\",\"port\":0,\"protocol\":\"tun\","
       << "\"settings\":{\"name\":\"tun0\",\"mtu\":1500},"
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

// -------------------- JNI Bridge --------------------
struct JniEnvGuard {
    JNIEnv* env = nullptr;
    bool attached = false;
    JniEnvGuard() {
        if (!g_vm) return;
        if (g_vm->GetEnv((void**)&env, JNI_VERSION_1_6) == JNI_EDETACHED) {
            if (g_vm->AttachCurrentThread(&env, nullptr) == JNI_OK) attached = true;
        }
    }
    ~JniEnvGuard() {
        if (attached && g_vm) g_vm->DetachCurrentThread();
    }
};

static std::string jniFetchUrl(const std::string& url) {
    JniEnvGuard j;
    if (!j.env || !g_activity || !g_hostClass) return "";
    jmethodID mid = j.env->GetMethodID(g_hostClass, "fetchUrl", "(Ljava/lang/String;)Ljava/lang/String;");
    jstring jUrl = j.env->NewStringUTF(url.c_str());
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
    jstring jCfg = j.env->NewStringUTF(testJson.c_str());
    jlong ms = j.env->CallLongMethod(g_activity, mid, jCfg);
    j.env->DeleteLocalRef(jCfg);
    return (long)ms;
}

static void jniStartOrSwitchVpn(const std::string& fullJson, const std::string& label, bool isSwitch) {
    JniEnvGuard j;
    if (!j.env || !g_activity || !g_hostClass) return;
    const char* mname = isSwitch ? "switchVpnConfig" : "requestStartVpn";
    jmethodID mid = j.env->GetMethodID(g_hostClass, mname, "(Ljava/lang/String;Ljava/lang/String;)V");
    jstring jCfg = j.env->NewStringUTF(fullJson.c_str());
    jstring jLbl = j.env->NewStringUTF(label.c_str());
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
    jstring jTxt = j.env->NewStringUTF(text.c_str());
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

// -------------------- Core Engine --------------------
static void connectIndex(int idx, bool isSwitch) {
    Node target;
    {
        std::lock_guard<std::mutex> lk(g_stateMtx);
        if (idx < 0 || idx >= (int)g_nodes.size()) return;
        g_activeIdx = idx;
        target = g_nodes[idx];
        g_vpnState = VpnState::Connecting;
        g_statusMsg = "LINKING " + target.remark;
    }
    std::string lbl = target.remark + " (" + std::to_string(target.delayMs < 9999 ? target.delayMs : 0) + "ms)";
    jniStartOrSwitchVpn(buildXrayJson(target, true), lbl, isSwitch);
}

static void syncAndProbeAsync(bool autoConnectAfter) {
    if (g_isSyncing.exchange(true)) return;
    std::thread([autoConnectAfter]() {
        {
            std::lock_guard<std::mutex> lk(g_stateMtx);
            g_statusMsg = "SYNCING GITHUB FEED...";
        }

        std::string repo = SHAHAB_REPO;
        std::string urls[2] = {
            "https://cdn.jsdelivr.net/gh/" + repo + "@main/dist/nodes.txt",
            "https://raw.githubusercontent.com/" + repo + "/main/dist/nodes.txt"
        };

        std::string payload;
        for (const auto& u : urls) {
            payload = jniFetchUrl(u);
            if (!payload.empty()) break;
        }

        std::string cacheFile = jniFilesPath() + "/nodes_cache.txt";
        if (!payload.empty()) {
            std::ofstream ofs(cacheFile);
            ofs << payload;
        } else {
            std::ifstream ifs(cacheFile);
            if (ifs.good()) {
                std::ostringstream ss;
                ss << ifs.rdbuf();
                payload = ss.str();
            }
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
            g_statusMsg = "FEED UNREACHABLE";
            g_isSyncing = false;
            return;
        }

        {
            std::lock_guard<std::mutex> lk(g_stateMtx);
            g_nodes = parsed;
            g_statusMsg = "PROBING ON YOUR ISP...";
        }

        g_isProbing = true;
        g_probedCount = 0;
        g_probeTotal = (int)parsed.size();
        std::atomic<size_t> cursor{0};
        std::vector<std::thread> workers;
        int threads = std::min(8, (int)parsed.size());
        for (int t = 0; t < threads; ++t) {
            workers.emplace_back([&]() {
                while (true) {
                    size_t i = cursor.fetch_add(1);
                    if (i >= parsed.size()) break;
                    long d = jniMeasureDelay(buildXrayJson(parsed[i], false));
                    parsed[i].tested = true;
                    parsed[i].delayMs = (d > 0 && d < 6000) ? (int)d : 9999;
                    g_probedCount.fetch_add(1);
                    if (g_probedCount.load() % 6 == 0) {
                        std::lock_guard<std::mutex> lk(g_stateMtx);
                        g_nodes = parsed;
                    }
                }
            });
        }
        for (auto& w : workers) w.join();

        std::sort(parsed.begin(), parsed.end(), [](const Node& a, const Node& b) {
            return a.delayMs < b.delayMs;
        });

        bool hasHealthy = false;
        {
            std::lock_guard<std::mutex> lk(g_stateMtx);
            g_nodes = parsed;
            if (!g_nodes.empty() && g_nodes[0].delayMs < 9999) {
                g_activeIdx = 0;
                hasHealthy = true;
                if (!autoConnectAfter) g_statusMsg = "BEST LOCKED: " + std::to_string(g_nodes[0].delayMs) + " MS";
            } else {
                g_statusMsg = "NO HEALTHY ROUTE FOUND";
            }
        }
        g_isProbing = false;
        g_isSyncing = false;

        if (autoConnectAfter && hasHealthy) {
            connectIndex(0, false);
        }
    }).detach();
}

// -------------------- JNI Callbacks --------------------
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
                if (g_nodes[cand].delayMs < 9999) {
                    nextIdx = cand;
                    break;
                }
            }
            if (nextIdx == -1) nextIdx = (g_activeIdx + 1) % n;
            g_shakeWave = 1.0f;
        }
        if (nextIdx >= 0) connectIndex(nextIdx, true);
    }).detach();
}

extern "C" JNIEXPORT void JNICALL
Java_ir_shahab_stealth_ShahabHost_onNativeVpnState(JNIEnv* env, jclass, jint state, jstring info) {
    const char* c = info ? env->GetStringUTFChars(info, nullptr) : "";
    std::string msg = c ? c : "";
    if (info && c) env->ReleaseStringUTFChars(info, c);

    std::lock_guard<std::mutex> lk(g_stateMtx);
    g_vpnState = static_cast<VpnState>(state);
    if (!msg.empty()) g_statusMsg = msg;
    if (g_vpnState == VpnState::Idle) {
        g_rxRate = 0;
        g_txRate = 0;
    }
}

extern "C" JNIEXPORT void JNICALL
Java_ir_shahab_stealth_ShahabHost_onNativeTraffic(JNIEnv*, jclass, jlong rxRate, jlong txRate) {
    g_rxRate = rxRate;
    g_txRate = txRate;
    std::lock_guard<std::mutex> lk(g_stateMtx);
    g_rxHist.pop_front();
    g_rxHist.push_back((float)rxRate / 1024.0f);
    g_txHist.pop_front();
    g_txHist.push_back((float)txRate / 1024.0f);
}

// -------------------- Studio Vector Primitives --------------------
static std::string fmtRate(int64_t bps) {
    char buf[32];
    if (bps >= 1048576) snprintf(buf, sizeof(buf), "%.1f MB/s", bps / 1048576.0);
    else snprintf(buf, sizeof(buf), "%.0f KB/s", bps / 1024.0);
    return buf;
}

static void drawCard(ImDrawList* dl, ImVec2 a, ImVec2 b, float r, ImU32 fill, ImU32 rim = Pal::RIM_LIGHT) {
    dl->AddRectFilled(ImVec2(a.x - 2, a.y + 4), ImVec2(b.x + 2, b.y + 7), Pal::SHADOW_COL, r + 2);
    dl->AddRectFilled(a, b, fill, r);
    dl->AddRect(a, b, Pal::BORDER_DIM, r, 0, 1.0f);
    dl->AddLine(ImVec2(a.x + r, a.y + 1.0f), ImVec2(b.x - r, a.y + 1.0f), rim, 1.2f);
}

static void drawTextFont(ImDrawList* dl, ImFont* f, ImVec2 pos, ImU32 col, const char* txt) {
    dl->AddText(f ? f : ImGui::GetFont(), f ? f->FontSize : ImGui::GetFontSize(), pos, col, txt);
}

static ImVec2 calcTextFont(ImFont* f, const char* txt) {
    if (!f) return ImGui::CalcTextSize(txt);
    return f->CalcTextSizeA(f->FontSize, FLT_MAX, 0.0f, txt);
}

static void drawPill(ImDrawList* dl, ImVec2 pos, const char* txt, ImU32 fg, ImU32 bg) {
    ImVec2 sz = calcTextFont(g_fMicro, txt);
    float px = 9.0f * g_dp * 0.42f;
    float py = 4.0f * g_dp * 0.42f;
    ImVec2 b(pos.x + sz.x + px * 2, pos.y + sz.y + py * 2);
    dl->AddRectFilled(pos, b, bg, (b.y - pos.y) * 0.5f);
    dl->AddRect(pos, b, withAlpha(fg, 90), (b.y - pos.y) * 0.5f, 0, 1.0f);
    drawTextFont(dl, g_fMicro, ImVec2(pos.x + px, pos.y + py), fg, txt);
}

static void drawShahabEmblem(ImDrawList* dl, ImVec2 c, float r, ImU32 col) {
    ImVec2 top(c.x, c.y - r);
    ImVec2 right(c.x + r * 0.72f, c.y);
    ImVec2 bot(c.x, c.y + r);
    ImVec2 left(c.x - r * 0.72f, c.y);
    ImVec2 pts[4] = { top, right, bot, left };
    dl->AddConvexPolyFilled(pts, 4, col);
    float ir = r * 0.46f;
    ImVec2 ipts[4] = { ImVec2(c.x, c.y - ir), ImVec2(c.x + ir * 0.72f, c.y),
                       ImVec2(c.x, c.y + ir), ImVec2(c.x - ir * 0.72f, c.y) };
    dl->AddConvexPolyFilled(ipts, 4, Pal::VOID_TOP);
    dl->AddCircleFilled(c, r * 0.16f, Pal::ALABASTER, 12);
}

static void drawSignalBars(ImDrawList* dl, ImVec2 bl, int delayMs, bool tested, float s) {
    int bars = 0;
    ImU32 col = Pal::SLATE_DIM;
    if (tested && delayMs < 9999) {
        if (delayMs < 220) { bars = 4; col = Pal::EMERALD; }
        else if (delayMs < 450) { bars = 3; col = Pal::EMERALD; }
        else if (delayMs < 850) { bars = 2; col = Pal::AMBER; }
        else { bars = 1; col = Pal::ROSE; }
    }
    float bw = 3.2f * s, gap = 2.6f * s;
    for (int i = 0; i < 4; ++i) {
        float bh = (4.5f + i * 3.2f) * s;
        ImVec2 p0(bl.x + i * (bw + gap), bl.y - bh);
        ImVec2 p1(p0.x + bw, bl.y);
        dl->AddRectFilled(p0, p1, (i < bars) ? col : Pal::SLATE_DIM, 1.5f);
    }
}

static void drawNavIcon(ImDrawList* dl, int idx, ImVec2 c, float r, ImU32 col) {
    if (idx == 0) { // Precision Reticle
        dl->AddCircle(c, r * 0.78f, col, 24, 1.8f);
        dl->AddCircleFilled(c, r * 0.24f, col, 12);
        dl->AddLine(ImVec2(c.x - r, c.y), ImVec2(c.x - r * 0.48f, c.y), col, 1.8f);
        dl->AddLine(ImVec2(c.x + r * 0.48f, c.y), ImVec2(c.x + r, c.y), col, 1.8f);
    } else if (idx == 1) { // Server Stack
        for (int k = -1; k <= 1; ++k) {
            float y = c.y + k * r * 0.56f;
            dl->AddRect(ImVec2(c.x - r * 0.8f, y - r * 0.18f), ImVec2(c.x + r * 0.8f, y + r * 0.18f), col, 3.0f, 0, 1.6f);
        }
    } else { // QR Matrix Glyph
        float d = r * 0.72f, b = r * 0.34f;
        dl->AddRect(ImVec2(c.x - d, c.y - d), ImVec2(c.x - d + b * 2, c.y - d + b * 2), col, 2.0f, 0, 1.6f);
        dl->AddRect(ImVec2(c.x + d - b * 2, c.y - d), ImVec2(c.x + d, c.y - d + b * 2), col, 2.0f, 0, 1.6f);
        dl->AddRect(ImVec2(c.x - d, c.y + d - b * 2), ImVec2(c.x - d + b * 2, c.y + d), col, 2.0f, 0, 1.6f);
        dl->AddRectFilled(ImVec2(c.x + d - b * 1.6f, c.y + d - b * 1.6f), ImVec2(c.x + d, c.y + d), col, 2.0f);
    }
}

// -------------------- Tactical Constellation Horizon --------------------
static void drawSignalHorizon(ImDrawList* dl, ImVec2 tl, ImVec2 br, float t,
                              const std::vector<Node>& nodes, int activeIdx,
                              VpnState st, float s) {
    ImVec2 c((tl.x + br.x) * 0.5f, lerpf(tl.y, br.y, 0.56f));
    float w = br.x - tl.x;
    float h = br.y - tl.y;
    float rx = w * 0.44f;
    float ry = h * 0.34f;

    ImU32 accent = lerpColor(Pal::SLATE, Pal::EMERALD, g_connectBlend);
    if (g_probeBlend > 0.1f) accent = lerpColor(accent, Pal::AMBER, g_probeBlend);
    if (st == VpnState::Error) accent = Pal::ROSE;

    // Subtle radial horizon aura
    dl->AddCircleFilled(c, rx * 0.75f, withAlpha(accent, (uint8_t)(18 + 14 * g_connectBlend)), 48);

    // Isometric elliptical horizon rings
    for (int ring = 1; ring <= 3; ++ring) {
        float k = ring / 3.0f;
        int segs = 48;
        dl->PathClear();
        for (int i = 0; i <= segs; ++i) {
            float a = (float)i / segs * 6.28318f;
            dl->PathLineTo(ImVec2(c.x + cosf(a) * rx * k, c.y + sinf(a) * ry * k));
        }
        dl->PathStroke(withAlpha(accent, (uint8_t)(ring == 3 ? 45 : 24)), 0, 1.1f);
    }

    // Horizon cross-axis ticks
    dl->AddLine(ImVec2(c.x - rx * 1.05f, c.y), ImVec2(c.x + rx * 1.05f, c.y), withAlpha(Pal::SLATE, 32), 1.0f);
    dl->AddLine(ImVec2(c.x, c.y - ry * 1.15f), ImVec2(c.x, c.y + ry * 1.15f), withAlpha(Pal::SLATE, 32), 1.0f);

    // Radar sweep beam while probing
    if (g_probeBlend > 0.05f) {
        float ang = t * 2.8f;
        ImVec2 tip(c.x + cosf(ang) * rx, c.y + sinf(ang) * ry);
        ImVec2 tip2(c.x + cosf(ang - 0.35f) * rx, c.y + sinf(ang - 0.35f) * ry);
        dl->AddTriangleFilled(c, tip2, tip, withAlpha(Pal::AMBER, (uint8_t)(45 * g_probeBlend)));
        dl->AddLine(c, tip, withAlpha(Pal::AMBER, (uint8_t)(160 * g_probeBlend)), 1.6f);
    }

    // Constellation dots representing live nodes
    int maxDots = std::min(36, (int)nodes.size());
    for (int i = 0; i < maxDots; ++i) {
        float a = i * 2.39996f + t * 0.08f; // golden angle orbital distribution
        float rad = (i == activeIdx) ? 0.0f : (0.28f + 0.68f * ((i * 37 % 100) / 100.0f));
        ImVec2 p(c.x + cosf(a) * rx * rad, c.y + sinf(a) * ry * rad);
        ImU32 dcol = Pal::SLATE_DIM;
        if (nodes[i].tested) {
            dcol = (nodes[i].delayMs < 400) ? Pal::EMERALD :
                   (nodes[i].delayMs < 9999 ? Pal::AMBER : withAlpha(Pal::ROSE, 90));
        }
        if (i == activeIdx) {
            // Active node reticle lock
            dl->AddCircle(p, 16.0f * s, withAlpha(accent, 160), 24, 1.5f);
            dl->AddCircleFilled(p, 4.5f * s, accent, 12);
        } else {
            dl->AddCircleFilled(p, 2.3f * s, dcol, 8);
        }
    }

    // Shake-to-hop shockwave ring
    if (g_shakeWave > 0.01f) {
        float prog = 1.0f - g_shakeWave;
        dl->AddCircle(c, rx * (0.15f + prog * 0.95f), withAlpha(Pal::ICE_CYAN, (uint8_t)(210 * g_shakeWave)), 48, 2.5f);
    }

    // Hero Metric Typography overlay
    char heroStr[32] = "OFFLINE";
    char subStr[48] = "TAP ENGAGE BELOW";
    if (g_isProbing.load() || g_isSyncing.load()) {
        int tot = g_probeTotal.load();
        if (tot > 0) snprintf(heroStr, sizeof(heroStr), "%d/%d", g_probedCount.load(), tot);
        else snprintf(heroStr, sizeof(heroStr), "SYNC");
        snprintf(subStr, sizeof(subStr), "PROBING YOUR ISP");
    } else if (st == VpnState::Connecting) {
        snprintf(heroStr, sizeof(heroStr), "LINK");
        snprintf(subStr, sizeof(subStr), "ESTABLISHING TUNNEL");
    } else if (st == VpnState::Connected && activeIdx >= 0 && activeIdx < (int)nodes.size()) {
        int ms = nodes[activeIdx].delayMs;
        if (ms < 9999) snprintf(heroStr, sizeof(heroStr), "%d MS", ms);
        else snprintf(heroStr, sizeof(heroStr), "LIVE");
        snprintf(subStr, sizeof(subStr), "STEALTH TUNNEL ACTIVE");
    } else if (activeIdx >= 0 && activeIdx < (int)nodes.size() && nodes[activeIdx].delayMs < 9999) {
        snprintf(heroStr, sizeof(heroStr), "%d MS", nodes[activeIdx].delayMs);
        snprintf(subStr, sizeof(subStr), "FASTEST NODE READY");
    }

    ImVec2 hsz = calcTextFont(g_fHero, heroStr);
    ImVec2 ssz = calcTextFont(g_fMicro, subStr);
    drawTextFont(dl, g_fHero, ImVec2(c.x - hsz.x * 0.5f, tl.y + 8 * s), Pal::ALABASTER, heroStr);
    drawTextFont(dl, g_fMicro, ImVec2(c.x - ssz.x * 0.5f, tl.y + 8 * s + hsz.y + 4 * s), accent, subStr);
}

// -------------------- Main Studio UI Render --------------------
static void renderShahabUI() {
    ImGuiIO& io = ImGui::GetIO();
    float W = io.DisplaySize.x;
    float H = io.DisplaySize.y;
    float s = g_dp * 0.42f;
    float dt = clampf(io.DeltaTime, 0.001f, 0.05f);
    float t = (float)ImGui::GetTime();

    if (g_copyTimer > 0.0f) g_copyTimer = std::max(0.0f, g_copyTimer - dt);
    if (g_shakeWave > 0.0f) g_shakeWave = std::max(0.0f, g_shakeWave - dt * 1.4f);

    VpnState st;
    std::string status;
    std::vector<Node> nodes;
    int activeIdx;
    std::deque<float> rxH, txH;
    {
        std::lock_guard<std::mutex> lk(g_stateMtx);
        st = g_vpnState;
        status = g_statusMsg;
        nodes = g_nodes;
        activeIdx = g_activeIdx;
        rxH = g_rxHist;
        txH = g_txHist;
    }

    float targetConnect = (st == VpnState::Connected) ? 1.0f : (st == VpnState::Connecting ? 0.5f : 0.0f);
    float targetProbe = (g_isProbing.load() || g_isSyncing.load()) ? 1.0f : 0.0f;
    g_connectBlend = lerpf(g_connectBlend, targetConnect, clampf(dt * 6.0f, 0.0f, 1.0f));
    g_probeBlend   = lerpf(g_probeBlend, targetProbe, clampf(dt * 7.0f, 0.0f, 1.0f));
    g_tabPillPos   = lerpf(g_tabPillPos, (float)g_activeTab, clampf(dt * 14.0f, 0.0f, 1.0f));

    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(W, H));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(0, 0, 0, 0));
    ImGui::Begin("##ShahabStudio", nullptr,
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings);

    ImDrawList* dl = ImGui::GetWindowDrawList();

    // Atmospheric Vertical Backdrop with state-responsive top horizon glow
    ImU32 topBg = lerpColor(Pal::VOID_TOP, Pal::EMERALD_DARK, g_connectBlend * 0.55f);
    if (g_probeBlend > 0.1f) topBg = lerpColor(topBg, Pal::AMBER_DARK, g_probeBlend * 0.45f);
    dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(W, H * 0.48f), topBg, topBg, Pal::VOID_TOP, Pal::VOID_TOP);
    dl->AddRectFilled(ImVec2(0, H * 0.48f), ImVec2(W, H), Pal::VOID_BOT);

    float padX = 20.0f * s;
    float topY = 42.0f * s;

    // ---------------- Top Studio Header ----------------
    drawShahabEmblem(dl, ImVec2(padX + 12 * s, topY + 12 * s), 11.5f * s,
                     lerpColor(Pal::ICE_CYAN, Pal::EMERALD, g_connectBlend));
    drawTextFont(dl, g_fTitle, ImVec2(padX + 32 * s, topY + 2 * s), Pal::ALABASTER, "SHAHAB");

    // Right status pills: IR BYPASS + READY COUNT
    int healthyCount = 0;
    for (const auto& n : nodes) if (n.delayMs < 9999) ++healthyCount;
    char cntBuf[24];
    snprintf(cntBuf, sizeof(cntBuf), "%d READY", healthyCount);
    ImVec2 csz = calcTextFont(g_fMicro, cntBuf);
    float pillW1 = csz.x + 18 * s;
    drawPill(dl, ImVec2(W - padX - pillW1, topY + 2 * s), cntBuf, Pal::ICE_CYAN, withAlpha(Pal::ICE_CYAN, 26));
    drawPill(dl, ImVec2(W - padX - pillW1 - 96 * s, topY + 2 * s), "IR DIRECT", Pal::EMERALD, withAlpha(Pal::EMERALD, 26));

    float contentTop = topY + 42.0f * s;
    float dockH = 66.0f * s;
    float dockY = H - dockH - 18.0f * s;
    float contentBot = dockY - 14.0f * s;

    // ---------------- TAB 0: CORE ----------------
    if (g_activeTab == 0) {
        float horizonH = (contentBot - contentTop) * 0.37f;
        drawSignalHorizon(dl, ImVec2(padX, contentTop), ImVec2(W - padX, contentTop + horizonH),
                          t, nodes, activeIdx, st, s);

        // Active Node Route Card
        float cardY = contentTop + horizonH + 10.0f * s;
        float cardH = 96.0f * s;
        drawCard(dl, ImVec2(padX, cardY), ImVec2(W - padX, cardY + cardH), 18.0f * s, Pal::SURF_1);

        if (activeIdx >= 0 && activeIdx < (int)nodes.size()) {
            const Node& cur = nodes[activeIdx];
            drawTextFont(dl, g_fTitle, ImVec2(padX + 16 * s, cardY + 14 * s), Pal::ALABASTER, cur.remark.c_str());
            std::string hostLine = cur.host + ":" + std::to_string(cur.port);
            if (hostLine.size() > 30) hostLine = hostLine.substr(0, 30);
            drawTextFont(dl, g_fBody, ImVec2(padX + 16 * s, cardY + 42 * s), Pal::SLATE, hostLine.c_str());

            drawPill(dl, ImVec2(padX + 16 * s, cardY + 66 * s), cur.tag.c_str(), Pal::ICE_CYAN, withAlpha(Pal::ICE_CYAN, 26));
            drawPill(dl, ImVec2(padX + 94 * s, cardY + 66 * s), "SHAKE-HOP ARMED", Pal::SLATE, withAlpha(Pal::SLATE, 24));
            drawSignalBars(dl, ImVec2(W - padX - 38 * s, cardY + 44 * s), cur.delayMs, cur.tested, s);
        } else {
            drawTextFont(dl, g_fBody, ImVec2(padX + 16 * s, cardY + 26 * s), Pal::SLATE, status.c_str());
            drawPill(dl, ImVec2(padX + 16 * s, cardY + 58 * s), "AUTO-PROBE ON TAP", Pal::AMBER, withAlpha(Pal::AMBER, 26));
        }

        // Smooth Area Waveform Card
        float actionH = 58.0f * s;
        float resyncH = 32.0f * s;
        float actionY = contentBot - actionH - resyncH - 10.0f * s;
        float waveY = cardY + cardH + 10.0f * s;
        float waveH = std::max(72.0f * s, actionY - waveY - 12.0f * s);

        if (waveH > 58.0f * s) {
            drawCard(dl, ImVec2(padX, waveY), ImVec2(W - padX, waveY + waveH), 18.0f * s, Pal::SURF_1);
            std::string rxS = "DOWN " + fmtRate(g_rxRate.load());
            std::string txS = "UP " + fmtRate(g_txRate.load());
            drawTextFont(dl, g_fMicro, ImVec2(padX + 16 * s, waveY + 12 * s), Pal::EMERALD, rxS.c_str());
            ImVec2 txSz = calcTextFont(g_fMicro, txS.c_str());
            drawTextFont(dl, g_fMicro, ImVec2(W - padX - txSz.x - 16 * s, waveY + 12 * s), Pal::ICE_CYAN, txS.c_str());

            float maxV = 24.0f;
            for (float v : rxH) maxV = std::max(maxV, v);
            for (float v : txH) maxV = std::max(maxV, v);

            float gx0 = padX + 14 * s, gx1 = W - padX - 14 * s;
            float gy0 = waveY + 34 * s, gy1 = waveY + waveH - 12 * s;
            if (gy1 > gy0 + 12) {
                dl->AddLine(ImVec2(gx0, gy1), ImVec2(gx1, gy1), Pal::BORDER_DIM, 1.0f);
                for (size_t i = 1; i < rxH.size(); ++i) {
                    float x0 = gx0 + (gx1 - gx0) * ((float)(i - 1) / (rxH.size() - 1));
                    float x1 = gx0 + (gx1 - gx0) * ((float)i / (rxH.size() - 1));
                    float y0 = gy1 - (gy1 - gy0) * clampf(rxH[i - 1] / maxV, 0.0f, 1.0f);
                    float y1 = gy1 - (gy1 - gy0) * clampf(rxH[i] / maxV, 0.0f, 1.0f);
                    dl->AddQuadFilled(ImVec2(x0, y0), ImVec2(x1, y1), ImVec2(x1, gy1), ImVec2(x0, gy1),
                                      withAlpha(Pal::EMERALD, 36));
                    dl->AddLine(ImVec2(x0, y0), ImVec2(x1, y1), Pal::EMERALD, 2.2f);

                    float uy0 = gy1 - (gy1 - gy0) * clampf(txH[i - 1] / maxV, 0.0f, 1.0f);
                    float uy1 = gy1 - (gy1 - gy0) * clampf(txH[i] / maxV, 0.0f, 1.0f);
                    dl->AddLine(ImVec2(x0, uy0), ImVec2(x1, uy1), withAlpha(Pal::ICE_CYAN, 200), 1.6f);
                }
            }
        }

        // Thumb-Zone Primary Action Pill + Quick Hop Button
        float hopW = 62.0f * s;
        float mainW = (W - padX * 2) - hopW - 10.0f * s;

        ImGui::SetCursorScreenPos(ImVec2(padX, actionY));
        bool clickedMain = ImGui::InvisibleButton("##EngagePill", ImVec2(mainW, actionH));
        bool heldMain = ImGui::IsItemActive();
        float inset = heldMain ? 2.5f * s : 0.0f;

        ImU32 btnBg = lerpColor(Pal::ALABASTER, Pal::EMERALD, g_connectBlend);
        if (g_probeBlend > 0.2f || st == VpnState::Connecting) btnBg = Pal::AMBER;
        ImU32 btnFg = Pal::VOID_TOP;

        dl->AddRectFilled(ImVec2(padX + inset, actionY + inset),
                          ImVec2(padX + mainW - inset, actionY + actionH - inset),
                          btnBg, 18.0f * s);

        const char* btnLabel = "CONNECT FASTEST";
        if (g_isProbing.load() || g_isSyncing.load()) btnLabel = "SCANNING ISP...";
        else if (st == VpnState::Connecting) btnLabel = "LINKING TUNNEL...";
        else if (st == VpnState::Connected) btnLabel = "SECURED • TAP TO STOP";

        ImVec2 blsz = calcTextFont(g_fTitle, btnLabel);
        drawTextFont(dl, g_fTitle,
                     ImVec2(padX + (mainW - blsz.x) * 0.5f, actionY + (actionH - blsz.y) * 0.5f),
                     btnFg, btnLabel);

        if (clickedMain) {
            if (st == VpnState::Connected || st == VpnState::Connecting) {
                jniStopVpn();
            } else if (!g_isSyncing.load()) {
                if (!nodes.empty() && activeIdx >= 0 && activeIdx < (int)nodes.size() && nodes[activeIdx].delayMs < 9999) {
                    connectIndex(activeIdx, false);
                } else {
                    syncAndProbeAsync(true);
                }
            }
        }

        // Instant Hop Button (>>)
        float hx = padX + mainW + 10.0f * s;
        ImGui::SetCursorScreenPos(ImVec2(hx, actionY));
        bool clickedHop = ImGui::InvisibleButton("##QuickHop", ImVec2(hopW, actionH));
        float hin = ImGui::IsItemActive() ? 2.0f * s : 0.0f;
        drawCard(dl, ImVec2(hx + hin, actionY + hin), ImVec2(hx + hopW - hin, actionY + actionH - hin), 18.0f * s, Pal::SURF_2);
        ImVec2 hlsz = calcTextFont(g_fTitle, ">>");
        drawTextFont(dl, g_fTitle, ImVec2(hx + (hopW - hlsz.x) * 0.5f, actionY + (actionH - hlsz.y) * 0.5f), Pal::ICE_CYAN, ">>");
        if (clickedHop && !nodes.empty()) {
            int nxt = (activeIdx + 1) % (int)nodes.size();
            g_shakeWave = 1.0f;
            connectIndex(nxt, st == VpnState::Connected);
        }

        // Subtle Resync Link under primary pill
        float ry = actionY + actionH + 8.0f * s;
        const char* rtxt = g_isSyncing.load() ? "UPDATING FROM GITHUB SERVER..." : "REFRESH & RE-PROBE GITHUB FEED";
        ImVec2 rsz = calcTextFont(g_fMicro, rtxt);
        drawTextFont(dl, g_fMicro, ImVec2((W - rsz.x) * 0.5f, ry + 4 * s), Pal::SLATE, rtxt);
        ImGui::SetCursorScreenPos(ImVec2(padX, ry));
        if (ImGui::InvisibleButton("##ResyncTxt", ImVec2(W - padX * 2, resyncH))) {
            syncAndProbeAsync(false);
        }
    }
    // ---------------- TAB 1: NODES (Kinetic Touch Momentum List) ----------------
    else if (g_activeTab == 1) {
        const char* fnames[4] = { "ALL", "REALITY", "HY2", "FAST" };
        float fw = (W - padX * 2 - 18 * s) / 4.0f;
        float fy = contentTop + 4 * s;
        for (int i = 0; i < 4; ++i) {
            float fx = padX + i * (fw + 6 * s);
            bool sel = (g_nodeFilter == i);
            dl->AddRectFilled(ImVec2(fx, fy), ImVec2(fx + fw, fy + 32 * s),
                              sel ? withAlpha(Pal::ICE_CYAN, 36) : Pal::SURF_1, 12.0f * s);
            dl->AddRect(ImVec2(fx, fy), ImVec2(fx + fw, fy + 32 * s),
                        sel ? Pal::ICE_CYAN : Pal::BORDER_DIM, 12.0f * s, 0, 1.0f);
            ImVec2 tsz = calcTextFont(g_fMicro, fnames[i]);
            drawTextFont(dl, g_fMicro, ImVec2(fx + (fw - tsz.x) * 0.5f, fy + (32 * s - tsz.y) * 0.5f),
                         sel ? Pal::ICE_CYAN : Pal::SLATE, fnames[i]);
            ImGui::SetCursorScreenPos(ImVec2(fx, fy));
            ImGui::PushID(400 + i);
            if (ImGui::InvisibleButton("##Flt", ImVec2(fw, 32 * s))) {
                g_nodeFilter = i;
                g_nodesScrollY = 0;
                g_nodesScrollVel = 0;
            }
            ImGui::PopID();
        }

        std::vector<int> filtered;
        for (int i = 0; i < (int)nodes.size(); ++i) {
            if (g_nodeFilter == 1 && nodes[i].tag != "REALITY") continue;
            if (g_nodeFilter == 2 && nodes[i].proto != "HY2") continue;
            if (g_nodeFilter == 3 && (!nodes[i].tested || nodes[i].delayMs >= 450)) continue;
            filtered.push_back(i);
        }

        float listTop = fy + 44 * s;
        float rowH = 68.0f * s;
        float rowGap = 10.0f * s;
        float viewH = contentBot - listTop;
        float totalH = filtered.empty() ? 0.0f : filtered.size() * (rowH + rowGap) - rowGap;
        float maxScroll = std::max(0.0f, totalH - viewH);

        ImVec2 mpos = io.MousePos;
        bool inList = (mpos.x >= padX && mpos.x <= W - padX && mpos.y >= listTop && mpos.y <= contentBot);
        if (ImGui::IsMouseClicked(0) && inList) {
            g_draggingList = true;
            g_dragMoved = false;
            g_dragStart = mpos;
            g_nodesScrollVel = 0.0f;
        }
        int tappedOrigIdx = -1;
        if (g_draggingList && ImGui::IsMouseDown(0)) {
            if (fabsf(mpos.y - g_dragStart.y) > 10.0f * s) g_dragMoved = true;
            if (g_dragMoved) {
                g_nodesScrollY -= io.MouseDelta.y;
                g_nodesScrollVel = -io.MouseDelta.y / dt;
            }
        }
        if (g_draggingList && ImGui::IsMouseReleased(0)) {
            if (!g_dragMoved && inList) {
                float relY = (mpos.y - listTop) + g_nodesScrollY;
                int row = (int)(relY / (rowH + rowGap));
                if (row >= 0 && row < (int)filtered.size()) tappedOrigIdx = filtered[row];
            }
            g_draggingList = false;
        }
        if (!g_draggingList) {
            g_nodesScrollY += g_nodesScrollVel * dt;
            g_nodesScrollVel *= powf(0.03f, dt);
        }
        g_nodesScrollY = clampf(g_nodesScrollY, 0.0f, maxScroll);

        dl->PushClipRect(ImVec2(padX - 4, listTop), ImVec2(W - padX + 4, contentBot), true);
        if (filtered.empty()) {
            const char* em = "NO MATCHING NODES • SYNC OR CHANGE FILTER";
            ImVec2 esz = calcTextFont(g_fMicro, em);
            drawTextFont(dl, g_fMicro, ImVec2((W - esz.x) * 0.5f, listTop + viewH * 0.45f), Pal::SLATE, em);
        } else {
            for (int r = 0; r < (int)filtered.size(); ++r) {
                float y0 = listTop + r * (rowH + rowGap) - g_nodesScrollY;
                if (y0 + rowH < listTop || y0 > contentBot) continue;
                int origIdx = filtered[r];
                const Node& n = nodes[origIdx];
                bool isCur = (origIdx == activeIdx);

                drawCard(dl, ImVec2(padX, y0), ImVec2(W - padX, y0 + rowH), 16.0f * s,
                         isCur ? Pal::SURF_2 : Pal::SURF_1,
                         isCur ? withAlpha(Pal::EMERALD, 150) : Pal::RIM_LIGHT);
                if (isCur) {
                    dl->AddRect(ImVec2(padX, y0), ImVec2(W - padX, y0 + rowH), Pal::EMERALD, 16.0f * s, 0, 1.5f);
                }

                drawTextFont(dl, g_fBody, ImVec2(padX + 16 * s, y0 + 12 * s), Pal::ALABASTER, n.remark.c_str());
                std::string meta = n.proto + " / " + n.tag + "  •  " + n.host;
                if (meta.size() > 32) meta = meta.substr(0, 32);
                drawTextFont(dl, g_fMicro, ImVec2(padX + 16 * s, y0 + 40 * s), Pal::SLATE, meta.c_str());

                drawSignalBars(dl, ImVec2(W - padX - 88 * s, y0 + 44 * s), n.delayMs, n.tested, s);
                char ms[16];
                if (!n.tested) snprintf(ms, sizeof(ms), "WAIT");
                else if (n.delayMs >= 9999) snprintf(ms, sizeof(ms), "DEAD");
                else snprintf(ms, sizeof(ms), "%d ms", n.delayMs);
                ImU32 mcol = !n.tested ? Pal::SLATE : (n.delayMs < 400 ? Pal::EMERALD : (n.delayMs < 9999 ? Pal::AMBER : Pal::ROSE));
                ImVec2 msz = calcTextFont(g_fMicro, ms);
                drawTextFont(dl, g_fMicro, ImVec2(W - padX - msz.x - 16 * s, y0 + 26 * s), mcol, ms);
            }
        }
        dl->PopClipRect();

        if (tappedOrigIdx >= 0) {
            connectIndex(tappedOrigIdx, st == VpnState::Connected);
            g_activeTab = 0;
        }
    }
    // ---------------- TAB 2: STEALTH PASS (QR SHARE) ----------------
    else if (g_activeTab == 2) {
        if (activeIdx >= 0 && activeIdx < (int)nodes.size()) {
            const Node& cur = nodes[activeIdx];
            float cardW = W - padX * 2;
            float passTop = contentTop + 14.0f * s;
            float passH = contentBot - passTop - 14.0f * s;

            drawCard(dl, ImVec2(padX, passTop), ImVec2(padX + cardW, passTop + passH), 24.0f * s, Pal::SURF_1);

            // Pass Header Strip
            dl->AddRectFilled(ImVec2(padX, passTop), ImVec2(padX + cardW, passTop + 48 * s), Pal::SURF_2, 24.0f * s, ImDrawFlags_RoundCornersTop);
            drawTextFont(dl, g_fMicro, ImVec2(padX + 20 * s, passTop + 18 * s), Pal::ICE_CYAN, "SHAHAB STEALTH PASS");
            std::string pTag = cur.proto + " • " + cur.tag;
            ImVec2 ptsz = calcTextFont(g_fMicro, pTag.c_str());
            drawTextFont(dl, g_fMicro, ImVec2(padX + cardW - ptsz.x - 20 * s, passTop + 18 * s), Pal::EMERALD, pTag.c_str());

            // Crisp White QR Container with Viewfinder Brackets
            qrcodegen::QrCode qr = qrcodegen::QrCode::encodeText(cur.rawUri.c_str(), qrcodegen::QrCode::Ecc::MEDIUM);
            int qSz = qr.getSize();
            float qrBox = std::min(cardW - 56 * s, passH * 0.50f);
            float quiet = 14.0f * s;
            float cell = (qrBox - quiet * 2.0f) / (float)qSz;
            ImVec2 qTL((W - qrBox) * 0.5f, passTop + 72.0f * s);
            ImVec2 qBR(qTL.x + qrBox, qTL.y + qrBox);

            dl->AddRectFilled(qTL, qBR, IM_COL32(248, 250, 254, 255), 18.0f * s);
            for (int y = 0; y < qSz; ++y) {
                for (int x = 0; x < qSz; ++x) {
                    if (qr.getModule(x, y)) {
                        ImVec2 m0(qTL.x + quiet + x * cell, qTL.y + quiet + y * cell);
                        ImVec2 m1(m0.x + cell + 0.35f, m0.y + cell + 0.35f);
                        dl->AddRectFilled(m0, m1, Pal::VOID_TOP);
                    }
                }
            }

            // Server Metadata
            float metaY = qBR.y + 22.0f * s;
            ImVec2 rsz = calcTextFont(g_fTitle, cur.remark.c_str());
            drawTextFont(dl, g_fTitle, ImVec2((W - rsz.x) * 0.5f, metaY), Pal::ALABASTER, cur.remark.c_str());

            const char* sub = "SCAN WITH V2RAYNG / NEKOBOX / SHADOWROCKET";
            ImVec2 ssz = calcTextFont(g_fMicro, sub);
            drawTextFont(dl, g_fMicro, ImVec2((W - ssz.x) * 0.5f, metaY + 28 * s), Pal::SLATE, sub);

            // Tactile Copy URI Button
            float btnW = cardW - 40 * s;
            float btnH = 50.0f * s;
            float btnX = padX + 20 * s;
            float btnY = passTop + passH - btnH - 22 * s;
            ImU32 cBg = (g_copyTimer > 0.0f) ? Pal::EMERALD : Pal::ALABASTER;
            dl->AddRectFilled(ImVec2(btnX, btnY), ImVec2(btnX + btnW, btnY + btnH), cBg, 16.0f * s);
            const char* cTxt = (g_copyTimer > 0.0f) ? "COPIED TO CLIPBOARD" : "COPY CONFIGURATION URI";
            ImVec2 ctsz = calcTextFont(g_fBody, cTxt);
            drawTextFont(dl, g_fBody, ImVec2(btnX + (btnW - ctsz.x) * 0.5f, btnY + (btnH - ctsz.y) * 0.5f), Pal::VOID_TOP, cTxt);

            ImGui::SetCursorScreenPos(ImVec2(btnX, btnY));
            if (ImGui::InvisibleButton("##CopyShareUri", ImVec2(btnW, btnH))) {
                jniCopyClipboard(cur.rawUri);
                g_copyTimer = 2.0f;
            }
        } else {
            const char* em = "CONNECT TO A NODE FIRST TO GENERATE PASS";
            ImVec2 esz = calcTextFont(g_fMicro, em);
            drawTextFont(dl, g_fMicro, ImVec2((W - esz.x) * 0.5f, H * 0.44f), Pal::SLATE, em);
        }
    }

    // ---------------- Floating Glass Segmented Dock ----------------
    drawCard(dl, ImVec2(padX, dockY), ImVec2(W - padX, dockY + dockH), 22.0f * s, Pal::SURF_1);
    float tabW = (W - padX * 2) / 3.0f;

    // Animated sliding pill indicator
    float indX = padX + g_tabPillPos * tabW + 6.0f * s;
    dl->AddRectFilled(ImVec2(indX, dockY + 6 * s), ImVec2(indX + tabW - 12 * s, dockY + dockH - 6 * s),
                      Pal::SURF_2, 16.0f * s);
    dl->AddRect(ImVec2(indX, dockY + 6 * s), ImVec2(indX + tabW - 12 * s, dockY + dockH - 6 * s),
                Pal::RIM_LIGHT, 16.0f * s, 0, 1.0f);

    const char* tNames[3] = { "CORE", "NODES", "SHARE" };
    for (int i = 0; i < 3; ++i) {
        float tx = padX + i * tabW;
        bool sel = (g_activeTab == i);
        ImU32 col = sel ? Pal::ALABASTER : Pal::SLATE;
        drawNavIcon(dl, i, ImVec2(tx + tabW * 0.5f, dockY + 23 * s), 9.5f * s, sel ? Pal::EMERALD : Pal::SLATE);
        ImVec2 lsz = calcTextFont(g_fMicro, tNames[i]);
        drawTextFont(dl, g_fMicro, ImVec2(tx + (tabW - lsz.x) * 0.5f, dockY + 41 * s), col, tNames[i]);

        ImGui::SetCursorScreenPos(ImVec2(tx, dockY));
        ImGui::PushID(200 + i);
        if (ImGui::InvisibleButton("##DockTab", ImVec2(tabW, dockH))) {
            g_activeTab = i;
        }
        ImGui::PopID();
    }

    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

// -------------------- EGL / OpenGL ES 3 (with 4x MSAA) & Lifecycle --------------------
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
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
        EGL_BLUE_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_RED_SIZE, 8,
        EGL_DEPTH_SIZE, 16,
        EGL_SAMPLE_BUFFERS, 1, EGL_SAMPLES, 4,
        EGL_NONE
    };
    const EGLint stdAttribs[] = {
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
        EGL_BLUE_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_RED_SIZE, 8,
        EGL_DEPTH_SIZE, 16,
        EGL_NONE
    };

    EGLConfig cfg;
    EGLint numCfg = 0;
    eglChooseConfig(g_eglDisplay, msaaAttribs, &cfg, 1, &numCfg);
    if (numCfg == 0) eglChooseConfig(g_eglDisplay, stdAttribs, &cfg, 1, &numCfg);

    EGLint fmt;
    eglGetConfigAttrib(g_eglDisplay, cfg, EGL_NATIVE_VISUAL_ID, &fmt);
    ANativeWindow_setBuffersGeometry(app->window, 0, 0, fmt);

    g_eglSurface = eglCreateWindowSurface(g_eglDisplay, cfg, app->window, nullptr);
    const EGLint ctxAttribs[] = { EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE };
    g_eglContext = eglCreateContext(g_eglDisplay, cfg, EGL_NO_CONTEXT, ctxAttribs);
    eglMakeCurrent(g_eglDisplay, g_eglSurface, g_eglSurface, g_eglContext);
    eglSwapInterval(g_eglDisplay, 1);

    int32_t density = AConfiguration_getDensity(app->config);
    g_dp = clampf(density / 160.0f, 1.8f, 4.0f);
    float s = g_dp * 0.42f;

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    ImGui::GetStyle().AntiAliasedLines = true;
    ImGui::GetStyle().AntiAliasedFill = true;

    AAssetManager* am = app->activity->assetManager;
    g_fBody  = loadAssetFont(am, "font.ttf", 15.0f * s * 2.1f);
    g_fHero  = loadAssetFont(am, "font_bold.ttf", 34.0f * s * 2.1f);
    g_fTitle = loadAssetFont(am, "font_bold.ttf", 17.5f * s * 2.1f);
    g_fMicro = loadAssetFont(am, "font_bold.ttf", 11.5f * s * 2.1f);

    if (!g_fBody) {
        ImFontConfig fc;
        fc.SizePixels = 16.0f * g_dp;
        g_fBody = io.Fonts->AddFontDefault(&fc);
    }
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
    g_eglDisplay = EGL_NO_DISPLAY;
    g_eglContext = EGL_NO_CONTEXT;
    g_eglSurface = EGL_NO_SURFACE;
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
            if (app->destroyRequested) {
                shutdownGraphics();
                return;
            }
        }
        if (!g_initialized) continue;

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplAndroid_NewFrame();
        ImGui::NewFrame();

        renderShahabUI();

        ImGui::Render();
        ImGuiIO& io = ImGui::GetIO();
        glViewport(0, 0, (int)io.DisplaySize.x, (int)io.DisplaySize.y);
        glClearColor(0.027f, 0.031f, 0.043f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        eglSwapBuffers(g_eglDisplay, g_eglSurface);
    }
}
