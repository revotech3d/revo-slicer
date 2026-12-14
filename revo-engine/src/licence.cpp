// [r]evo engine – licence. RevoEngine runs with a licence signed by Revotech (Ed25519), or in full without one.
// Copyright (c) 2026 Revotech Sp. z o.o. Licensed under the GNU AGPL-3.0, see LICENSE.
#include "licence.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iterator>
#include <vector>

extern "C" int crypto_sign_open(unsigned char *, unsigned long long *, const unsigned char *, unsigned long long,
                                const unsigned char *);

namespace revo {
namespace {

#ifdef REVO_LICENCE_TEST_KEY
const char *const PUBLIC_KEY_B64 = REVO_LICENCE_TEST_KEY;
#else
// Revotech's licence key (SubjectPublicKeyInfo, DER, base64), the same one Revo OS checks machine licences with.
const char *const PUBLIC_KEY_B64 = "MCowBQYDK2VwAyEA+GdqsvnNhxkv3xLlRPhUwMrWZ4NziFFDrO1K9VK0mT4=";
#endif

std::vector<unsigned char> b64decode(const std::string &s)
{
    std::vector<unsigned char> out;
    int                        val = 0, bits = -8;
    for (unsigned char c : s) {
        int d;
        if (c >= 'A' && c <= 'Z') d = c - 'A';
        else if (c >= 'a' && c <= 'z') d = c - 'a' + 26;
        else if (c >= '0' && c <= '9') d = c - '0' + 52;
        else if (c == '+' || c == '-') d = 62;
        else if (c == '/' || c == '_') d = 63;
        else continue;
        val = (val << 6) + d;
        bits += 6;
        if (bits >= 0) {
            out.push_back((unsigned char)((val >> bits) & 0xFF));
            bits -= 8;
        }
    }
    return out;
}

// The string value of "key" in a flat JSON object, unescaped; empty when absent.
std::string json_string(const std::string &json, const std::string &key)
{
    const std::string tag = "\"" + key + "\"";
    size_t            p   = json.find(tag);
    if (p == std::string::npos)
        return {};
    p = json.find(':', p + tag.size());
    if (p == std::string::npos)
        return {};
    p = json.find('"', p);
    if (p == std::string::npos)
        return {};
    std::string out;
    for (size_t i = p + 1; i < json.size(); ++i) {
        const char c = json[i];
        if (c == '"')
            return out;
        if (c == '\\' && i + 1 < json.size()) {
            const char e = json[++i];
            out += e == 'n' ? '\n' : e == 't' ? '\t' : e;
        } else
            out += c;
    }
    return {};
}

std::string read(const std::string &path)
{
    std::ifstream in(path, std::ios::binary);
    return in ? std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()) : std::string();
}

std::string today()
{
    const std::time_t t = std::time(nullptr);
    char              buf[16];
    std::strftime(buf, sizeof(buf), "%Y-%m-%d", std::gmtime(&t));
    return buf;
}

// Where a licence the user installs is kept: outside the program's folder, which may be
// read only (inside the slicer's app bundle).
std::string user_dir()
{
#ifdef _WIN32
    const char *base = std::getenv("APPDATA");
    std::string dir  = base ? std::string(base) + "\\RevoEngine" : std::string(".");
    (void)!std::system(("mkdir \"" + dir + "\" 2>nul").c_str());
#else
    const char *home = std::getenv("HOME");
#ifdef __APPLE__
    std::string dir = home ? std::string(home) + "/Library/Application Support/RevoEngine" : std::string(".");
#else
    std::string dir = home ? std::string(home) + "/.config/revo-engine" : std::string(".");
#endif
    (void)!std::system(("mkdir -p '" + dir + "' 2>/dev/null").c_str());
#endif
    return dir;
}

bool verify(const std::string &payload, const std::string &signature_b64)
{
    const auto der = b64decode(PUBLIC_KEY_B64);
    const auto sig = b64decode(signature_b64);
    if (der.size() < 32 || sig.size() != 64)
        return false;
    const unsigned char *pk = der.data() + der.size() - 32;
    std::vector<unsigned char> sm(sig.begin(), sig.end());
    sm.insert(sm.end(), payload.begin(), payload.end());
    std::vector<unsigned char> m(sm.size());
    unsigned long long         mlen = 0;
    return crypto_sign_open(m.data(), &mlen, sm.data(), sm.size(), pk) == 0;
}

} // namespace

Licence check_licence(const std::string &dir)
{
    Licence lic;
    const char *env  = std::getenv("REVO_ENGINE_LICENCE");
    const std::string udir = user_dir();
    std::string       text = read(env && *env ? std::string(env) : udir + "/licencja.json");
    if (text.empty() && !(env && *env))
        text = read(dir + "/licencja.json");
    if (!text.empty()) {
        const std::string payload = json_string(text, "payload"), signature = json_string(text, "signature");
        if (!payload.empty() && verify(payload, signature) && json_string(payload, "typ") == "revo-engine") {
            const std::string until = json_string(payload, "wygasa");
            if (until.empty() || until >= today()) {
                lic.ok     = true;
                lic.holder = json_string(payload, "klient");
                return lic;
            }
            lic.message = "RevoEngine licence expired on " + until + ". Contact Revotech: biuro@revo3d.pl.";
            return lic;
        }
        lic.message = "RevoEngine licence is not valid. Contact Revotech: biuro@revo3d.pl.";
        return lic;
    }
    // No licence: the engine runs in full, with no time limit.
    lic.ok = true;
    return lic;
}

} // namespace revo
