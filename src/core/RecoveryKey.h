#pragma once
// Recovery keys: the text a player saves at sign-up, and the messages it signs.
// Exactly the same as website/app/recoverykey.js (the website and the Cloudflare server),
// so a key made in the app works on the website and the other way round.
//
// A recovery key is 20 random bytes (160 bits), written as 36 letters and digits in 9 groups
// of 4. The last group is a check (the first 20 bits of the public key), so a typo is caught
// before anything is sent. The bytes become a separate Ed25519 key pair (seed = BLAKE2b-256 of
// a fixed label + the bytes). Only the public half goes to the server. It is NOT the account
// key and NOT the password.
#include <monocypher.h>

#include <array>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace RecoveryKey {

inline constexpr int  kEntropyBytes = 20;
inline constexpr int  kGroups = 9;              // 8 groups of key + 1 group of check
inline constexpr long long kChallengeSeconds = 300;   // a "recover my account" challenge lasts 5 minutes
inline constexpr const char* kAlphabet = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";   // Crockford: no I, L, O, U
inline constexpr const char* kSeedLabel = "gutsandbolts:recovery-key:v1";

inline std::string hexOf(const uint8_t* b, size_t n) {
    static const char* d = "0123456789abcdef";
    std::string s;
    for (size_t i = 0; i < n; ++i) { s += d[b[i] >> 4]; s += d[b[i] & 15]; }
    return s;
}
inline bool isHex(const std::string& s, size_t n) {
    if (s.size() != n) return false;
    for (char c : s) if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    return true;
}

// A key pair made from the 20 bytes. secret is wiped by the caller (crypto_wipe) when done.
struct Pair { uint8_t secret[64]; uint8_t pub[32]; };
inline Pair pairFromEntropy(const uint8_t* entropy) {
    std::vector<uint8_t> in(kSeedLabel, kSeedLabel + std::strlen(kSeedLabel));
    in.insert(in.end(), entropy, entropy + kEntropyBytes);
    uint8_t seed[32];
    crypto_blake2b(seed, 32, in.data(), in.size());
    crypto_wipe(in.data(), in.size());
    Pair p;
    crypto_eddsa_key_pair(p.secret, p.pub, seed);   // (wipes the seed)
    return p;
}

inline std::string checkGroup(const uint8_t* pub) {
    const unsigned v = (unsigned(pub[0]) << 12) | (unsigned(pub[1]) << 4) | (unsigned(pub[2]) >> 4);
    std::string s;
    for (int i = 3; i >= 0; --i) s += kAlphabet[(v >> (i * 5)) & 31];
    return s;
}

// 20 bytes + public key -> "XXXX-XXXX-...-XXXX".
inline std::string format(const uint8_t* entropy, const uint8_t* pub) {
    std::string raw;
    unsigned value = 0; int bits = 0;
    for (int i = 0; i < kEntropyBytes; ++i) {
        value = ((value << 8) | entropy[i]) & 0x1fff; bits += 8;
        while (bits >= 5) { raw += kAlphabet[(value >> (bits - 5)) & 31]; bits -= 5; }
    }
    raw += checkGroup(pub);
    std::string out;
    for (size_t i = 0; i < raw.size(); ++i) { if (i && i % 4 == 0) out += '-'; out += raw[i]; }
    return out;
}

// What someone typed (any case, spaces or dashes, O for 0, I/L for 1) -> the 36 letters, or "".
inline std::string clean(const std::string& text) {
    std::string s;
    for (char ch : text) {
        char c = (char)std::toupper((unsigned char)ch);
        if (c == ' ' || c == '-' || c == '\t' || c == '\n' || c == '\r') continue;
        if (c == 'O') c = '0';
        if (c == 'I' || c == 'L') c = '1';
        if (!std::strchr(kAlphabet, c) || c == 0) return "";
        s += c;
    }
    return s.size() == size_t(kGroups * 4) ? s : "";
}

// One typed group ("ab1o") -> "AB10", or "" if it isn't 4 key letters.
inline std::string cleanGroup(const std::string& typed) {
    std::string s;
    for (char ch : typed) {
        char c = (char)std::toupper((unsigned char)ch);
        if (c == ' ' || c == '-') continue;
        if (c == 'O') c = '0';
        if (c == 'I' || c == 'L') c = '1';
        if (!c || !std::strchr(kAlphabet, c)) return "";
        s += c;
    }
    return s.size() == 4 ? s : "";
}

// Typed text -> the key pair, if it's a real key (the check group matches). Else false.
inline bool read(const std::string& text, Pair& out, std::string* formatted = nullptr) {
    const std::string s = clean(text);
    if (s.empty()) return false;
    uint8_t entropy[kEntropyBytes];
    unsigned value = 0; int bits = 0, n = 0;
    for (int i = 0; i < 32; ++i) {
        value = ((value << 5) | unsigned(std::strchr(kAlphabet, s[i]) - kAlphabet)) & 0x1fff; bits += 5;
        if (bits >= 8) { entropy[n++] = uint8_t((value >> (bits - 8)) & 255); bits -= 8; }
    }
    if (n != kEntropyBytes) return false;
    out = pairFromEntropy(entropy);
    const bool ok = s.substr(32) == checkGroup(out.pub);
    if (ok && formatted) *formatted = format(entropy, out.pub);
    crypto_wipe(entropy, sizeof entropy);
    if (!ok) crypto_wipe(out.secret, 64);
    return ok;
}

// The text a recovery key signs (same lines as recoveryProofMessage in recoverykey.js).
//   signup:  account = device = the new account, username = the name being signed up
//   rotate:  account = the account, key = the NEW public key
//   recover: account = the account, device = the device asking, nonce/expires = the challenge
inline std::string proofMessage(const std::string& purpose, const std::string& account, const std::string& device,
                                const std::string& username, const std::string& key, const std::string& nonce, long long expires) {
    std::string name = username;
    for (char& c : name) c = (char)std::tolower((unsigned char)c);
    return "gutsandbolts:recovery:v1\npurpose:" + purpose + "\naccount:" + account + "\ndevice:" + (device.empty() ? "-" : device) +
           "\nusername:" + (name.empty() ? "-" : name) + "\nkey:" + key + "\nnonce:" + (nonce.empty() ? "-" : nonce) +
           "\nexpires:" + std::to_string(expires);
}

inline std::string sign(const Pair& p, const std::string& message) {
    uint8_t sig[64];
    crypto_eddsa_sign(sig, p.secret, reinterpret_cast<const uint8_t*>(message.data()), message.size());
    return hexOf(sig, 64);
}

// Does `sigHex` prove the holder of public key `keyHex` signed `message`? Never throws.
inline bool verify(const std::string& keyHex, const std::string& message, const std::string& sigHex) {
    if (!isHex(keyHex, 64) || !isHex(sigHex, 128)) return false;
    uint8_t pub[32], sig[64];
    for (int i = 0; i < 32; ++i) pub[i] = (uint8_t)std::stoi(keyHex.substr(i * 2, 2), nullptr, 16);
    for (int i = 0; i < 64; ++i) sig[i] = (uint8_t)std::stoi(sigHex.substr(i * 2, 2), nullptr, 16);
    return crypto_eddsa_check(sig, pub, reinterpret_cast<const uint8_t*>(message.data()), message.size()) == 0;
}

// The file the app saves (same words as recoveryFileText in recoverykey.js).
inline std::string fileText(const std::string& username, const std::string& keyText, const std::string& date) {
    return "Guts&Bolts recovery key\n=======================\n\nUsername: " + username + "\nRecovery key: " + keyText +
           "\nMade: " + date + "\n\nKeep this file private. Anyone who has this key can take over your account.\n"
           "Guts&Bolts staff can NOT see it, and can NOT get it back for you if you lose it.\n"
           "Use it at gutsandbolts.net/app/#/recover if you lose your password.\nFormat: GutsAndBoltsRecoveryKey v1\n";
}

} // namespace RecoveryKey
