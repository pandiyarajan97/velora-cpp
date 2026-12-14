#pragma once

#include <array>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <functional>
#include <iomanip>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#include "core.hpp"
#include "database.hpp"

namespace velora {

/// Self-contained pure C++20 SHA-256, HMAC-SHA256, PBKDF2-HMAC-SHA256, Base64URL, Sanctum PAT & HS256 JWT.
class Crypto {
public:
    static std::array<uint8_t, 32> sha256(const std::string& data) {
        static constexpr uint32_t k[64] = {
            0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
            0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
            0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
            0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
            0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
            0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
            0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
            0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2
        };
        uint32_t h[8] = {0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
        auto rotr = [](uint32_t x, uint32_t n) { return (x >> n) | (x << (32 - n)); };

        std::vector<uint8_t> msg(data.begin(), data.end());
        uint64_t bit_len = static_cast<uint64_t>(msg.size()) * 8;
        msg.push_back(0x80);
        while ((msg.size() % 64) != 56) msg.push_back(0x00);
        for (int i = 7; i >= 0; --i) msg.push_back(static_cast<uint8_t>((bit_len >> (i * 8)) & 0xff));

        for (std::size_t off = 0; off < msg.size(); off += 64) {
            uint32_t w[64]{};
            for (int i = 0; i < 16; ++i) {
                w[i] = (uint32_t(msg[off + i*4]) << 24) | (uint32_t(msg[off + i*4 + 1]) << 16) |
                       (uint32_t(msg[off + i*4 + 2]) << 8) | uint32_t(msg[off + i*4 + 3]);
            }
            for (int i = 16; i < 64; ++i) {
                uint32_t s0 = rotr(w[i-15], 7) ^ rotr(w[i-15], 18) ^ (w[i-15] >> 3);
                uint32_t s1 = rotr(w[i-2], 17) ^ rotr(w[i-2], 19) ^ (w[i-2] >> 10);
                w[i] = w[i-16] + s0 + w[i-7] + s1;
            }
            uint32_t a=h[0], b=h[1], c=h[2], d=h[3], e=h[4], f=h[5], g=h[6], hh=h[7];
            for (int i = 0; i < 64; ++i) {
                uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
                uint32_t ch = (e & f) ^ ((~e) & g);
                uint32_t temp1 = hh + S1 + ch + k[i] + w[i];
                uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
                uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
                uint32_t temp2 = S0 + maj;
                hh = g; g = f; f = e; e = d + temp1;
                d = c; c = b; b = a; a = temp1 + temp2;
            }
            h[0]+=a; h[1]+=b; h[2]+=c; h[3]+=d; h[4]+=e; h[5]+=f; h[6]+=g; h[7]+=hh;
        }
        std::array<uint8_t, 32> digest{};
        for (int i = 0; i < 8; ++i) {
            digest[i*4]   = static_cast<uint8_t>((h[i] >> 24) & 0xff);
            digest[i*4+1] = static_cast<uint8_t>((h[i] >> 16) & 0xff);
            digest[i*4+2] = static_cast<uint8_t>((h[i] >> 8) & 0xff);
            digest[i*4+3] = static_cast<uint8_t>(h[i] & 0xff);
        }
        return digest;
    }

    static std::string to_hex(const uint8_t* data, std::size_t len) {
        static constexpr char hex[] = "0123456789abcdef";
        std::string out;
        out.reserve(len * 2);
        for (std::size_t i = 0; i < len; ++i) {
            out.push_back(hex[(data[i] >> 4) & 0xf]);
            out.push_back(hex[data[i] & 0xf]);
        }
        return out;
    }

    static std::string sha256_hex(const std::string& data) {
        auto d = sha256(data);
        return to_hex(d.data(), d.size());
    }

    static std::array<uint8_t, 32> hmac_sha256(const std::string& key, const std::string& msg) {
        std::array<uint8_t, 64> k_pad{};
        if (key.size() > 64) {
            auto kh = sha256(key);
            std::memcpy(k_pad.data(), kh.data(), 32);
        } else {
            std::memcpy(k_pad.data(), key.data(), key.size());
        }
        std::string inner(64, '\0'), outer(64, '\0');
        for (int i = 0; i < 64; ++i) {
            inner[i] = static_cast<char>(k_pad[i] ^ 0x36);
            outer[i] = static_cast<char>(k_pad[i] ^ 0x5c);
        }
        auto ih = sha256(inner + msg);
        outer.append(reinterpret_cast<const char*>(ih.data()), 32);
        return sha256(outer);
    }

    static std::string base64url_encode(const uint8_t* data, std::size_t len) {
        static constexpr char tbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
        std::string out;
        for (std::size_t i = 0; i < len; i += 3) {
            uint32_t b = (uint32_t(data[i]) << 16) |
                         ((i + 1 < len ? uint32_t(data[i + 1]) : 0) << 8) |
                         (i + 2 < len ? uint32_t(data[i + 2]) : 0);
            out.push_back(tbl[(b >> 18) & 0x3f]);
            out.push_back(tbl[(b >> 12) & 0x3f]);
            if (i + 1 < len) out.push_back(tbl[(b >> 6) & 0x3f]);
            if (i + 2 < len) out.push_back(tbl[b & 0x3f]);
        }
        return out;
    }

    static bool constant_time_eq(const std::string& a, const std::string& b) {
        if (a.size() != b.size()) return false;
        unsigned char diff = 0;
        for (std::size_t i = 0; i < a.size(); ++i) diff |= static_cast<unsigned char>(a[i] ^ b[i]);
        return diff == 0;
    }
};

class HashManager {
public:
    static std::string make(const std::string& plain) {
        auto salt = Str::random(16);
        auto dk = pbkdf2_hex(plain, salt, 2000);
        return "pbkdf2$2000$" + salt + "$" + dk;
    }

    static bool check(const std::string& plain, const std::string& stored) {
        auto p1 = stored.find('$');
        if (p1 == std::string::npos) return false;
        auto p2 = stored.find('$', p1 + 1);
        auto p3 = stored.find('$', p2 + 1);
        if (p2 == std::string::npos || p3 == std::string::npos) return false;
        auto salt = stored.substr(p2 + 1, p3 - p2 - 1);
        auto expected = stored.substr(p3 + 1);
        return Crypto::constant_time_eq(pbkdf2_hex(plain, salt, 2000), expected);
    }

private:
    static std::string pbkdf2_hex(const std::string& password, const std::string& salt, int iter) {
        std::string block_in = salt;
        block_in.push_back(0); block_in.push_back(0); block_in.push_back(0); block_in.push_back(1);
        auto u = Crypto::hmac_sha256(password, block_in);
        auto t = u;
        for (int i = 2; i <= iter; ++i) {
            u = Crypto::hmac_sha256(password, std::string(reinterpret_cast<const char*>(u.data()), 32));
            for (int j = 0; j < 32; ++j) t[j] ^= u[j];
        }
        return Crypto::to_hex(t.data(), 32);
    }
};

class Gate {
public:
    using PolicyFn = std::function<bool(const Row&, const Row&)>;

    void policy(const std::string& resource, const std::string& ability, PolicyFn fn) {
        std::lock_guard lock(mu_);
        policies_[resource + ":" + ability] = std::move(fn);
    }

    bool allows(const Row& user, const std::string& ability, const std::string& resource, const Row& target) const {
        std::lock_guard lock(mu_);
        auto it = policies_.find(resource + ":" + ability);
        return it != policies_.end() && it->second(user, target);
    }

private:
    mutable std::mutex mu_;
    std::unordered_map<std::string, PolicyFn> policies_;
};

class AuthManager {
public:
    AuthManager(DatabaseManager& db, std::string app_key)
        : db_(db), secret_(std::move(app_key)) {}

    std::optional<Row> attempt(const std::string& email, const std::string& password) {
        auto user = db_.table("users").where("email", JsonValue(email)).first();
        if (!user.has_value()) return std::nullopt;
        if (!HashManager::check(password, user->at("password").as_string())) return std::nullopt;
        return user;
    }

    std::string issue_token(const Row& user, const std::string& name = "api-token") {
        auto plain = Str::random(32);
        auto pat = db_.table("personal_access_tokens").insert(Row{
            {"user_id", user.at("id")},
            {"name", JsonValue(name)},
            {"token", JsonValue(Crypto::sha256_hex(plain))},
            {"created_at", JsonValue(utc_now_iso())}
        });
        return pat.at("id").as_string() + "|" + plain;
    }

    std::optional<Row> verify_token(const std::string& bearer) {
        std::string tok = Str::trim(bearer);
        if (tok.rfind("Bearer ", 0) == 0 || tok.rfind("bearer ", 0) == 0) {
            tok = Str::trim(tok.substr(7));
        }
        auto bar = tok.find('|');
        if (bar == std::string::npos) return std::nullopt;
        auto id_str = tok.substr(0, bar);
        auto plain = tok.substr(bar + 1);
        auto pat = db_.table("personal_access_tokens")
            .where("id", JsonValue(id_str))
            .where("token", JsonValue(Crypto::sha256_hex(plain)))
            .first();
        if (!pat.has_value()) return std::nullopt;
        return db_.table("users").where("id", pat->at("user_id")).first();
    }

    std::string issue_jwt(long long sub, long long ttl_sec = 3600) const {
        std::string h_str = R"({"alg":"HS256","typ":"JWT"})";
        std::string p_str = JsonValue(JsonObject{
            {"sub", sub},
            {"exp", static_cast<long long>(std::time(nullptr)) + ttl_sec}
        }).dump();
        auto hdr = Crypto::base64url_encode(reinterpret_cast<const uint8_t*>(h_str.data()), h_str.size());
        auto pay = Crypto::base64url_encode(reinterpret_cast<const uint8_t*>(p_str.data()), p_str.size());
        auto sig_bytes = Crypto::hmac_sha256(secret_, hdr + "." + pay);
        auto sig = Crypto::base64url_encode(sig_bytes.data(), 32);
        return hdr + "." + pay + "." + sig;
    }

private:
    DatabaseManager& db_;
    std::string secret_;
};

} // namespace velora
