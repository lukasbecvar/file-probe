#include <array>
#include <cctype>
#include <cstring>
#include <fstream>
#include <vector>
#include <algorithm>
#include "file_probe/hash.hpp"

namespace file_probe
{
    namespace
    {
        inline std::uint32_t rotl(std::uint32_t value, std::uint32_t count)
        {
            return (value << count) | (value >> (32 - count));
        }

        inline std::uint32_t rotr(std::uint32_t value, std::uint32_t count)
        {
            return (value >> count) | (value << (32 - count));
        }

        std::string to_hex(const std::uint8_t* data, std::size_t length)
        {
            static const char* kDigits = "0123456789abcdef";
            std::string out;
            out.reserve(length * 2);
            for (std::size_t i = 0; i < length; ++i)
            {
                out += kDigits[data[i] >> 4];
                out += kDigits[data[i] & 0x0F];
            }
            return out;
        }

        template <typename Derived> class BlockHasher
        {
            public:
                void update(const std::uint8_t* data, std::size_t length)
                {
                    bit_count_ += static_cast<std::uint64_t>(length) * 8;
                    if (buffer_size_ > 0)
                    {
                        const std::size_t to_copy = std::min(kBlockSize - buffer_size_, length);
                        std::memcpy(buffer_.data() + buffer_size_, data, to_copy);
                        buffer_size_ += to_copy;
                        data += to_copy;
                        length -= to_copy;
                        if (buffer_size_ == kBlockSize)
                        {
                            static_cast<Derived*>(this)->process_block(buffer_.data());
                            buffer_size_ = 0;
                        }
                    }
                    while (length >= kBlockSize)
                    {
                        static_cast<Derived*>(this)->process_block(data);
                        data += kBlockSize;
                        length -= kBlockSize;
                    }
                    if (length > 0)
                    {
                        std::memcpy(buffer_.data(), data, length);
                        buffer_size_ = length;
                    }
                }

            protected:
                static constexpr std::size_t kBlockSize = 64;
                void pad(bool little_endian_length)
                {
                    const std::uint64_t bits = bit_count_;
                    buffer_[buffer_size_++] = 0x80;
                    if (buffer_size_ > 56)
                    {
                        std::fill(buffer_.begin() + static_cast<std::ptrdiff_t>(buffer_size_), buffer_.end(), 0);
                        static_cast<Derived*>(this)->process_block(buffer_.data());
                        buffer_size_ = 0;
                    }
                    std::fill(buffer_.begin() + static_cast<std::ptrdiff_t>(buffer_size_), buffer_.begin() + 56, 0);
                    for (int i = 0; i < 8; ++i)
                    {
                        const int shift = little_endian_length ? i * 8 : (7 - i) * 8;
                        buffer_[56 + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>((bits >> shift) & 0xFF);
                    }
                    static_cast<Derived*>(this)->process_block(buffer_.data());
                    buffer_size_ = 0;
                }

                std::array<std::uint8_t, kBlockSize> buffer_ {};
                std::size_t buffer_size_ = 0;
                std::uint64_t bit_count_ = 0;
        };

        class Md5: public BlockHasher<Md5>
        {
            public:
                std::string hex_digest()
                {
                    pad(true);
                    std::array<std::uint8_t, 16> digest {};
                    for (std::size_t i = 0; i < 4; ++i)
                    {
                        for (std::size_t b = 0; b < 4; ++b)
                        {
                            digest[i * 4 + b] = static_cast<std::uint8_t>((state_[i] >> (8 * b)) & 0xFF);
                        }
                    }
                    return to_hex(digest.data(), digest.size());
                }

                void process_block(const std::uint8_t* block)
                {
                    static const std::uint32_t k[64] =
                    {
                        0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
                        0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
                        0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
                        0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
                        0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
                        0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
                        0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
                        0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391
                    };
                    static const std::uint32_t r[64] =
                    {
                        7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
                        5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20,
                        4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
                        6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21
                    };

                    std::uint32_t m[16];
                    for (std::size_t i = 0; i < 16; ++i)
                    {
                        m[i] = static_cast<std::uint32_t>(block[i * 4]) | (static_cast<std::uint32_t>(block[i * 4 + 1]) << 8) | (static_cast<std::uint32_t>(block[i * 4 + 2]) << 16) | (static_cast<std::uint32_t>(block[i * 4 + 3]) << 24);
                    }

                    std::uint32_t a = state_[0], b = state_[1], c = state_[2], d = state_[3];
                    for (std::uint32_t i = 0; i < 64; ++i)
                    {
                        std::uint32_t f = 0;
                        std::uint32_t g = 0;
                        if (i < 16)
                        {
                            f = (b & c) | (~b & d);
                            g = i;
                        }
                        else if (i < 32)
                        {
                            f = (d & b) | (~d & c);
                            g = (5 * i + 1) % 16;
                        }
                        else if (i < 48)
                        {
                            f = b ^ c ^ d;
                            g = (3 * i + 5) % 16;
                        }
                        else
                        {
                            f = c ^ (b | ~d);
                            g = (7 * i) % 16;
                        }
                        const std::uint32_t temp = d;
                        d = c;
                        c = b;
                        b = b + rotl(a + f + k[i] + m[g], r[i]);
                        a = temp;
                    }
                    state_[0] += a;
                    state_[1] += b;
                    state_[2] += c;
                    state_[3] += d;
                }

            private:
                std::array<std::uint32_t, 4> state_ {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
        };

        class Sha1 : public BlockHasher<Sha1>
        {
            public:
                std::string hex_digest()
                {
                    pad(false);
                    std::array<std::uint8_t, 20> digest {};
                    for (std::size_t i = 0; i < 5; ++i)
                    {
                        for (std::size_t b = 0; b < 4; ++b)
                        {
                            digest[i * 4 + b] = static_cast<std::uint8_t>((state_[i] >> (24 - 8 * b)) & 0xFF);
                        }
                    }
                    return to_hex(digest.data(), digest.size());
                }

                void process_block(const std::uint8_t* block)
                {
                    std::uint32_t w[80];
                    for (std::size_t i = 0; i < 16; ++i)
                    {
                        w[i] = (static_cast<std::uint32_t>(block[i * 4]) << 24) | (static_cast<std::uint32_t>(block[i * 4 + 1]) << 16) | (static_cast<std::uint32_t>(block[i * 4 + 2]) << 8) | static_cast<std::uint32_t>(block[i * 4 + 3]);
                    }
                    for (std::size_t i = 16; i < 80; ++i)
                    {
                        w[i] = rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
                    }

                    std::uint32_t a = state_[0], b = state_[1], c = state_[2], d = state_[3], e = state_[4];
                    for (std::size_t i = 0; i < 80; ++i)
                    {
                        std::uint32_t f = 0;
                        std::uint32_t k = 0;
                        if (i < 20)
                        {
                            f = (b & c) | (~b & d);
                            k = 0x5A827999;
                        }
                        else if (i < 40)
                        {
                            f = b ^ c ^ d;
                            k = 0x6ED9EBA1;
                        }
                        else if (i < 60)
                        {
                            f = (b & c) | (b & d) | (c & d);
                            k = 0x8F1BBCDC;
                        }
                        else
                        {
                            f = b ^ c ^ d;
                            k = 0xCA62C1D6;
                        }
                        const std::uint32_t temp = rotl(a, 5) + f + e + k + w[i];
                        e = d;
                        d = c;
                        c = rotl(b, 30);
                        b = a;
                        a = temp;
                    }
                    state_[0] += a;
                    state_[1] += b;
                    state_[2] += c;
                    state_[3] += d;
                    state_[4] += e;
                }

            private:
                std::array<std::uint32_t, 5> state_ {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
        };

        class Sha256: public BlockHasher<Sha256>
        {
            public:
                std::string hex_digest()
                {
                    pad(false);
                    std::array<std::uint8_t, 32> digest {};
                    for (std::size_t i = 0; i < 8; ++i)
                    {
                        for (std::size_t b = 0; b < 4; ++b)
                        {
                            digest[i * 4 + b] = static_cast<std::uint8_t>((state_[i] >> (24 - 8 * b)) & 0xFF);
                        }
                    }
                    return to_hex(digest.data(), digest.size());
                }

                void process_block(const std::uint8_t* block)
                {
                    static const std::uint32_t k[64] =
                    {
                        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
                        0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
                        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
                        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
                        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
                        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
                        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
                        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
                    };

                    std::uint32_t w[64];
                    for (std::size_t i = 0; i < 16; ++i)
                    {
                        w[i] = (static_cast<std::uint32_t>(block[i * 4]) << 24) | (static_cast<std::uint32_t>(block[i * 4 + 1]) << 16) | (static_cast<std::uint32_t>(block[i * 4 + 2]) << 8) | static_cast<std::uint32_t>(block[i * 4 + 3]);
                    }
                    for (std::size_t i = 16; i < 64; ++i)
                    {
                        const std::uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
                        const std::uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
                        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
                    }

                    std::uint32_t a = state_[0], b = state_[1], c = state_[2], d = state_[3];
                    std::uint32_t e = state_[4], f = state_[5], g = state_[6], h = state_[7];
                    for (std::size_t i = 0; i < 64; ++i)
                    {
                        const std::uint32_t s1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
                        const std::uint32_t ch = (e & f) ^ (~e & g);
                        const std::uint32_t temp1 = h + s1 + ch + k[i] + w[i];
                        const std::uint32_t s0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
                        const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
                        const std::uint32_t temp2 = s0 + maj;
                        h = g;
                        g = f;
                        f = e;
                        e = d + temp1;
                        d = c;
                        c = b;
                        b = a;
                        a = temp1 + temp2;
                    }
                    state_[0] += a;
                    state_[1] += b;
                    state_[2] += c;
                    state_[3] += d;
                    state_[4] += e;
                    state_[5] += f;
                    state_[6] += g;
                    state_[7] += h;
                }

            private:
                std::array<std::uint32_t, 8> state_ {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
        };
    }

    std::optional<HashResult> compute_hashes(const std::filesystem::path& path, const HashSelection& selection, const HashProgress& progress)
    {
        std::ifstream file(path, std::ios::binary);
        if (!file)
        {
            return std::nullopt;
        }

        Md5 md5;
        Sha1 sha1;
        Sha256 sha256;
        std::vector<std::uint8_t> buffer(1 << 20);
        std::uint64_t processed = 0;

        while (file)
        {
            file.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(buffer.size()));
            const auto bytes_read = static_cast<std::size_t>(file.gcount());
            if (bytes_read == 0)
            {
                break;
            }
            if (selection.md5) md5.update(buffer.data(), bytes_read);
            if (selection.sha1) sha1.update(buffer.data(), bytes_read);
            if (selection.sha256) sha256.update(buffer.data(), bytes_read);
            processed += bytes_read;
            if (progress)
            {
                progress(processed);
            }
        }

        if (file.bad() || !file.eof())
        {
            return std::nullopt;
        }

        HashResult result;
        if (selection.md5) result.md5 = md5.hex_digest();
        if (selection.sha1) result.sha1 = sha1.hex_digest();
        if (selection.sha256) result.sha256 = sha256.hex_digest();
        return result;
    }

    std::optional<std::string> compute_sha256(const std::filesystem::path& path)
    {
        HashSelection selection;
        selection.md5 = false;
        selection.sha1 = false;
        selection.sha256 = true;
        auto result = compute_hashes(path, selection);
        if (!result)
        {
            return std::nullopt;
        }
        return result->sha256;
    }

    std::string hash_hex(HashAlgorithm algorithm, const void* data, std::size_t length)
    {
        const auto* bytes = static_cast<const std::uint8_t*>(data);
        switch (algorithm)
        {
            case HashAlgorithm::Md5:
            {
                Md5 hasher;
                hasher.update(bytes, length);
                return hasher.hex_digest();
            }
            case HashAlgorithm::Sha1:
            {
                Sha1 hasher;
                hasher.update(bytes, length);
                return hasher.hex_digest();
            }
            case HashAlgorithm::Sha256:
            default:
            {
                Sha256 hasher;
                hasher.update(bytes, length);
                return hasher.hex_digest();
            }
        }
    }

    std::optional<HashAlgorithm> algorithm_for_digest(const std::string& hex_digest)
    {
        const bool all_hex = !hex_digest.empty() && std::all_of(hex_digest.begin(), hex_digest.end(), [](unsigned char c)
        {
            return std::isxdigit(c) != 0;
        });
        if (!all_hex)
        {
            return std::nullopt;
        }
        switch (hex_digest.size())
        {
            case 32: return HashAlgorithm::Md5;
            case 40: return HashAlgorithm::Sha1;
            case 64: return HashAlgorithm::Sha256;
            default: return std::nullopt;
        }
    }

    std::string algorithm_name(HashAlgorithm algorithm)
    {
        switch (algorithm)
        {
            case HashAlgorithm::Md5: return "MD5";
            case HashAlgorithm::Sha1: return "SHA-1";
            case HashAlgorithm::Sha256:
            default: return "SHA-256";
        }
    }
}
