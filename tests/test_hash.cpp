#include "framework.hpp"
#include "file_probe/hash.hpp"

using namespace file_probe;

TEST(md5_known_vectors) {
    auto md5 = [](const std::string& s) { return hash_hex(HashAlgorithm::Md5, s.data(), s.size()); };
    CHECK_EQ(md5(""), "d41d8cd98f00b204e9800998ecf8427e");
    CHECK_EQ(md5("abc"), "900150983cd24fb0d6963f7d28e17f72");
    CHECK_EQ(md5("message digest"), "f96b697d7cb7938d525a2f31aaf161d0");
    CHECK_EQ(md5("abcdefghijklmnopqrstuvwxyz"), "c3fcd3d76192e4007dfb496cca67e13b");
    CHECK_EQ(md5("The quick brown fox jumps over the lazy dog"), "9e107d9d372bb6826bd81d3542a419d6");
    std::string digits;
    for (int i = 0; i < 8; ++i) digits += "1234567890";  // 80 bytes, crosses a block boundary
    CHECK_EQ(md5(digits), "57edf4a22be3c955ac49da2e2107b67a");
}

TEST(sha1_known_vectors) {
    auto sha1 = [](const std::string& s) { return hash_hex(HashAlgorithm::Sha1, s.data(), s.size()); };
    CHECK_EQ(sha1(""), "da39a3ee5e6b4b0d3255bfef95601890afd80709");
    CHECK_EQ(sha1("abc"), "a9993e364706816aba3e25717850c26c9cd0d89d");
    CHECK_EQ(sha1("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"), "84983e441c3bd26ebaae4aa1f95129e5e54670f1");
}

TEST(sha256_known_vectors) {
    auto sha256 = [](const std::string& s) { return hash_hex(HashAlgorithm::Sha256, s.data(), s.size()); };
    CHECK_EQ(sha256(""), "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK_EQ(sha256("abc"), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK_EQ(sha256("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"),
             "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
}

TEST(million_a_vectors) {
    // Standard long-message vectors: exercise many blocks and the streaming buffer.
    const std::string million(1000000, 'a');
    CHECK_EQ(hash_hex(HashAlgorithm::Md5, million.data(), million.size()), "7707d6ae4e027c70eea2a935c2296f21");
    CHECK_EQ(hash_hex(HashAlgorithm::Sha1, million.data(), million.size()), "34aa973cd4c4daa4f61eeb2bdbad27316534016f");
    CHECK_EQ(hash_hex(HashAlgorithm::Sha256, million.data(), million.size()),
             "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");

    const auto path = test::write_file("million-a.txt", million);
    const auto result = compute_hashes(path, HashSelection {true, true, true});
    CHECK(result.has_value());
    CHECK_EQ(result->sha256.value_or(""), "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

TEST(file_hashes_match_memory_hashes) {
    // Sizes around the 64-byte block / 56-byte padding boundaries and the 1 MiB read buffer.
    for (std::size_t size : {0u, 1u, 55u, 56u, 63u, 64u, 65u, 119u, 120u, 128u, 1048575u, 1048576u, 3145745u}) {
        std::string data(size, '\0');
        for (std::size_t i = 0; i < data.size(); ++i) data[i] = static_cast<char>(i * 31 + 7);
        const auto path = test::write_file("hash-" + std::to_string(size) + ".bin", data);
        const auto result = compute_hashes(path, HashSelection {true, true, true});
        CHECK(result.has_value());
        if (!result) continue;
        CHECK_EQ(*result->md5, hash_hex(HashAlgorithm::Md5, data.data(), data.size()));
        CHECK_EQ(*result->sha1, hash_hex(HashAlgorithm::Sha1, data.data(), data.size()));
        CHECK_EQ(*result->sha256, hash_hex(HashAlgorithm::Sha256, data.data(), data.size()));
    }
}

TEST(hash_selection_and_progress) {
    const auto path = test::write_file("progress.bin", std::string(2500000, 'x'));
    std::uint64_t last = 0;
    int calls = 0;
    const auto result = compute_hashes(path, HashSelection {false, true, false}, [&](std::uint64_t done) {
        CHECK(done > last);
        last = done;
        ++calls;
    });
    CHECK(result.has_value());
    CHECK(!result->md5);
    CHECK(result->sha1.has_value());
    CHECK(!result->sha256);
    CHECK_EQ(last, 2500000u);
    CHECK(calls >= 3);
}

TEST(hash_missing_file) {
    CHECK(!compute_hashes(test::temp_dir() / "no-such-file", HashSelection {}));
    CHECK(!compute_sha256(test::temp_dir() / "no-such-file"));
}

TEST(digest_length_selects_algorithm) {
    CHECK(algorithm_for_digest(std::string(32, 'a')) == HashAlgorithm::Md5);
    CHECK(algorithm_for_digest(std::string(40, 'B')) == HashAlgorithm::Sha1);
    CHECK(algorithm_for_digest(std::string(64, '0')) == HashAlgorithm::Sha256);
    CHECK(!algorithm_for_digest(std::string(64, 'z')));
    CHECK(!algorithm_for_digest(std::string(48, 'a')));
    CHECK(!algorithm_for_digest("abc"));
    CHECK(!algorithm_for_digest(""));
    CHECK_EQ(algorithm_name(HashAlgorithm::Md5), "MD5");
    CHECK_EQ(algorithm_name(HashAlgorithm::Sha1), "SHA-1");
    CHECK_EQ(algorithm_name(HashAlgorithm::Sha256), "SHA-256");
}
