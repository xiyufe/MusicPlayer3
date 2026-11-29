// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// Tests for the derived-key modules: Unicode normalization, pinyin keys,
// work keys and the content fingerprint.
//
// Every expectation here comes from docs/DATA_MODEL.md sections 3.1, 3.2, 4
// and 4.6.  They are written as literals on purpose: if a normalization change
// alters an aggregation key, existing statistics stop lining up, so the values
// are part of the contract and not an implementation detail.

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "mp3/fingerprint.h"
#include "mp3/text_normalize.h"
#include "sha256.h"
#include "test_file.h"

namespace {

int g_failures = 0;

void check(bool condition, const char* what)
{
    if (!condition) {
        std::fprintf(stderr, "FAILED: %s\n", what);
        ++g_failures;
    }
}

void check_equal(const std::string& actual, const std::string& expected,
                 const char* what)
{
    if (actual == expected) return;
    std::fprintf(stderr, "FAILED: %s\n  expected: %s\n  actual:   %s\n", what,
                 expected.c_str(), actual.c_str());
    ++g_failures;
}

/// Encode one code point as UTF-8, for building expectations without escapes.
std::string utf8(std::int32_t cp)
{
    std::string out;
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
    return out;
}

void test_normalize_name()
{
    // Case folding and whitespace collapsing.
    check_equal(mp3::normalize_name("The Beatles"), "beatles", "the prefix dropped");
    check_equal(mp3::normalize_name("the  beatles"), "beatles", "prefix + fold spaces");
    check_equal(mp3::normalize_name("  The   Beatles  "), "beatles", "trim + fold + prefix");
    check_equal(mp3::normalize_name("THE BEATLES"), "beatles", "upper case folded");

    // Only a leading article is dropped, and only when a word follows it.
    check_equal(mp3::normalize_name("The The"), "the", "second article kept");
    check_equal(mp3::normalize_name("the"), "the", "bare article kept");
    check_equal(mp3::normalize_name("Theater"), "theater", "no false prefix match");

    // Diacritics are stripped, so "Beyonce" and "Beyoncé" share one artist row.
    check_equal(mp3::normalize_name("Beyonc" + utf8(0x00E9)), "beyonce", "accent stripped");
    check_equal(mp3::normalize_name(utf8(0x00C5) + "ngstr" + utf8(0x00F6) + "m"),
                "angstrom", "accent stripped from name");

    // NFC: "e" + combining acute must normalize like the precomposed form.
    check_equal(mp3::normalize_name("Beyonce" + utf8(0x0301)), "beyonce",
                "combining mark stripped");

    // Han text is unaffected: its readings are separate code points, not marks.
    check_equal(mp3::normalize_name(utf8(0x5468) + utf8(0x6770) + utf8(0x4F26)),
                utf8(0x5468) + utf8(0x6770) + utf8(0x4F26), "Han unchanged");

    // Full-width Latin is *not* folded: name_norm is NFC (composition only),
    // while work_key is NFKC.  The difference is deliberate -- an artist row is
    // a display-facing identity, and a work key is an aggregation key that wants
    // the most aggressive folding.
    check_equal(mp3::normalize_name(utf8(0xFF21) + utf8(0xFF22) + utf8(0xFF23)),
                utf8(0xFF41) + utf8(0xFF42) + utf8(0xFF43),
                "full-width letters lower-cased but not decomposed");
    check_equal(mp3::make_work_key(utf8(0xFF21), "x"), mp3::make_work_key("A", "x"),
                "work key folds full-width to ASCII through NFKC");

    check(mp3::normalize_name("").empty(), "empty stays empty");
    check(mp3::normalize_name("   ").empty(), "all spaces becomes empty");
}

void test_pinyin_key()
{
    // 周杰伦 -> zhou jie lun, one NUL between syllables.  The separators matter:
    // 李荣浩 (li rong hao) must sort before 林俊杰 (lin jun jie) because "li" is
    // a prefix of "lin", while concatenating the whole string would compare
    // "linjunjie" < "lironghao" and put them the wrong way round.
    const std::string zhou = utf8(0x5468) + utf8(0x6770) + utf8(0x4F26);
    check_equal(mp3::make_pinyin_key(zhou), std::string("zhou\0jie\0lun", 12),
                "pinyin key for 周杰伦");

    const std::string li_rong_hao = utf8(0x674E) + utf8(0x8363) + utf8(0x6D69);
    const std::string lin_jun_jie = utf8(0x6797) + utf8(0x4FCA) + utf8(0x6770);
    const std::string li_key = mp3::make_pinyin_key(li_rong_hao);
    const std::string lin_key = mp3::make_pinyin_key(lin_jun_jie);
    check(li_key < lin_key, "per-syllable key sorts 李荣浩 before 林俊杰");

    // Latin text keeps its own characters, so mixed names still sort sanely.
    // Written with \0 rather than \x00: a hex escape eats every following hex
    // digit, so "\x00d" would be 0x0D rather than NUL followed by 'd'.
    check_equal(mp3::make_pinyin_key("Beyond"), std::string("b\0e\0y\0o\0n\0d", 11),
                "latin falls back to characters");

    // Multi-reading characters use the first reading, fixed forever.
    check_equal(mp3::make_pinyin_key(utf8(0x91CD)), "zhong", "重 uses first reading");
    check_equal(mp3::make_pinyin_key(utf8(0x957F)), "zhang", "长 uses first reading");
    check_equal(mp3::make_pinyin_key(utf8(0x4E50)), "le", "乐 uses first reading");

    check(mp3::make_pinyin_key("").empty(), "empty pinyin key");
    check(mp3::has_han_characters(zhou), "detects Han");
    check(!mp3::has_han_characters("Beyond"), "latin is not Han");
    check(!mp3::has_han_characters(""), "empty is not Han");
}

void test_work_key()
{
    // The separator is 0x1f, and both sides lose whitespace and punctuation.
    check_equal(mp3::make_work_key("Bandari", "Snowdreams"),
                std::string("bandari\x1f" "snowdreams"), "work key simple");

    // This is the point of work_key: the two tag spellings are different artists
    // as raw strings but must aggregate into one work.
    check_equal(mp3::make_work_key("Bandari", "Snowdreams"),
                mp3::make_work_key("BANDARI", "snow dreams"), "case + space folded");
    check_equal(mp3::make_work_key("A feat. B", "X"),
                mp3::make_work_key("A feat. B", "X!"), "punctuation dropped from title");
    check_equal(mp3::make_work_key("A feat. B", "X"),
                mp3::make_work_key("A feat. B", "X?"), "question mark dropped");

    // Different artists must not collide just because the title matches.
    check(mp3::make_work_key("A", "X") != mp3::make_work_key("B", "X"),
          "artist separates works");

    check(mp3::make_work_key("", "").size() == 1, "empty work key is just the separator");
}

void test_sha256()
{
    // FIPS 180-4 known-answer tests.  If these pass, the hash is not going to be
    // the reason two identical files get different fingerprints.
    const auto digest_of = [](const std::string& input) {
        mp3::detail::Sha256 hasher;
        hasher.update(input.data(), input.size());
        std::uint8_t digest[mp3::detail::Sha256::kDigestBytes];
        hasher.finish(digest);
        return mp3::detail::sha256_hex(digest);
    };

    check_equal(digest_of(""),
                "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855",
                "sha256 of empty");
    check_equal(digest_of("abc"),
                "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
                "sha256 of abc");
    check_equal(digest_of("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"),
                "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1",
                "sha256 of the two-block message");

    // Multi-megabyte input, fed in awkward chunk sizes, must match the same
    // message hashed in one call -- this is the path a real audio window takes.
    std::string big(1000000, 'a');
    const std::string whole = digest_of(big);
    mp3::detail::Sha256 chunked;
    for (std::size_t offset = 0; offset < big.size();) {
        const std::size_t take = std::min<std::size_t>(7919, big.size() - offset);
        chunked.update(big.data() + offset, take);
        offset += take;
    }
    std::uint8_t digest[mp3::detail::Sha256::kDigestBytes];
    chunked.finish(digest);
    check_equal(mp3::detail::sha256_hex(digest), whole, "chunked update matches one-shot");
}

/// Write `bytes` to a file, returns false on failure.
bool write_bytes(const std::string& path, const std::vector<std::uint8_t>& bytes)
{
    std::FILE* file = mp3::test::utf8_fopen(path, "wb");
    if (file == nullptr) return false;
    const bool ok = bytes.empty() ||
                    std::fwrite(bytes.data(), 1, bytes.size(), file) == bytes.size();
    std::fclose(file);
    return ok;
}

/// A synthetic "FLAC" file: magic, one metadata block, then audio payload.
///
/// The locator only walks the metadata chain, so the audio bytes can be any
/// content -- the point is that changing a byte inside the payload changes the
/// fingerprint while changing the metadata does not.
std::vector<std::uint8_t> make_fake_flac(std::size_t audio_bytes,
                                        std::uint8_t audio_fill,
                                        std::size_t metadata_bytes)
{
    std::vector<std::uint8_t> bytes;
    bytes.insert(bytes.end(), {'f', 'L', 'a', 'C'});

    // STREAMINFO, 34 bytes, last=0.
    bytes.push_back(0x00);
    bytes.push_back(0x00);
    bytes.push_back(0x00);
    bytes.push_back(34);
    bytes.insert(bytes.end(), 34, 0x00);

    // PADDING, `metadata_bytes` long, last=1.
    const std::uint32_t length = static_cast<std::uint32_t>(metadata_bytes);
    bytes.push_back(0x81);
    bytes.push_back(static_cast<std::uint8_t>((length >> 16) & 0xFF));
    bytes.push_back(static_cast<std::uint8_t>((length >> 8) & 0xFF));
    bytes.push_back(static_cast<std::uint8_t>(length & 0xFF));
    bytes.insert(bytes.end(), metadata_bytes, 0x00);

    bytes.insert(bytes.end(), audio_bytes, audio_fill);
    return bytes;
}

void test_fingerprint()
{
    // The core promise: the same audio with different tag areas must produce the
    // same fingerprint.  This is what keeps ratings and play counts attached
    // when a file is re-tagged.
    const std::vector<std::uint8_t> small_meta = make_fake_flac(40000, 0x42, 1000);
    const std::vector<std::uint8_t> big_meta = make_fake_flac(40000, 0x42, 90000);

    check(write_bytes("fp_a.flac", small_meta), "write fp_a.flac");
    check(write_bytes("fp_b.flac", big_meta), "write fp_b.flac");

    std::string fp_a;
    std::string fp_b;
    check(mp3::compute_fingerprint("fp_a.flac", fp_a).ok(), "fingerprint a");
    check(mp3::compute_fingerprint("fp_b.flac", fp_b).ok(), "fingerprint b");
    check_equal(fp_a, fp_b, "metadata size does not change the fingerprint");
    check(fp_a.size() == 64, "fingerprint is 64 hex characters");

    // Changing one audio byte must change it.
    std::vector<std::uint8_t> altered = small_meta;
    altered.back() = 0x43;
    check(write_bytes("fp_c.flac", altered), "write fp_c.flac");
    std::string fp_c;
    check(mp3::compute_fingerprint("fp_c.flac", fp_c).ok(), "fingerprint c");
    check(fp_a != fp_c, "audio change changes the fingerprint");

    // Appending audio must change it too, via the length that goes into the hash.
    std::vector<std::uint8_t> longer = small_meta;
    longer.insert(longer.end(), 100, 0x42);
    check(write_bytes("fp_d.flac", longer), "write fp_d.flac");
    std::string fp_d;
    check(mp3::compute_fingerprint("fp_d.flac", fp_d).ok(), "fingerprint d");
    check(fp_a != fp_d, "audio length changes the fingerprint");

    // locate_audio_range must report the audio start, not the file start.
    mp3::AudioRange range;
    check(mp3::locate_audio_range("fp_a.flac", range).ok(), "locate fake flac");
    check(range.offset == static_cast<std::int64_t>(4 + 4 + 34 + 4 + 1000),
          "flac audio offset skips the metadata chain");
    check(range.length == 40000, "flac audio length");

    // An ID3v2 header on an MP3 must be skipped, and a trailing ID3v1 too.
    // The size field is syncsafe: 200 fits in the low two bytes (b8, b9), each
    // carrying seven bits, so 200 = (1 << 7) | 72.
    std::vector<std::uint8_t> id3(10 + 200, 0x00);
    id3[0] = 'I';
    id3[1] = 'D';
    id3[2] = '3';
    id3[3] = 3;
    id3[8] = static_cast<std::uint8_t>((200 >> 7) & 0x7F);
    id3[9] = static_cast<std::uint8_t>(200 & 0x7F);
    const std::vector<std::uint8_t> payload(30000, 0x11);
    id3.insert(id3.end(), payload.begin(), payload.end());
    std::vector<std::uint8_t> id3v1(128, 0x00);
    id3v1[0] = 'T';
    id3v1[1] = 'A';
    id3v1[2] = 'G';
    id3.insert(id3.end(), id3v1.begin(), id3v1.end());
    check(write_bytes("fp_e.mp3", id3), "write fp_e.mp3");

    mp3::AudioRange mp3_range;
    check(mp3::locate_audio_range("fp_e.mp3", mp3_range).ok(), "locate fake mp3");
    check(mp3_range.offset == 210, "id3v2 tag skipped");
    check(mp3_range.length == 30000, "id3v1 tag stripped from the end");

    // Same audio, different tags: identical fingerprint.
    std::vector<std::uint8_t> id3_no_tags = payload;
    check(write_bytes("fp_f.mp3", id3_no_tags), "write fp_f.mp3");
    std::string fp_e;
    std::string fp_f;
    check(mp3::compute_fingerprint("fp_e.mp3", fp_e).ok(), "fingerprint tagged mp3");
    check(mp3::compute_fingerprint("fp_f.mp3", fp_f).ok(), "fingerprint bare mp3");
    check_equal(fp_e, fp_f, "tags at both ends do not change the mp3 fingerprint");

    // A file too short to hold any audio is an error, not a silent hash.
    check(write_bytes("fp_g.mp3", {}), "write empty file");
    std::string unused;
    check(!mp3::compute_fingerprint("fp_g.mp3", unused).ok(), "empty file rejected");

    std::remove("fp_a.flac");
    std::remove("fp_b.flac");
    std::remove("fp_c.flac");
    std::remove("fp_d.flac");
    std::remove("fp_e.mp3");
    std::remove("fp_f.mp3");
    std::remove("fp_g.mp3");
}

/// A synthetic OGG file: one page of Vorbis header packets, then pages of audio.
///
/// Every packet is shorter than 255 bytes so each one occupies exactly one
/// lacing segment and a page boundary never splits a packet -- that keeps the
/// fixture readable.  `serial`, the per-page CRC and the granule positions are
/// all caller-controlled, which is what lets the test reproduce the real bug:
/// a re-muxed file has identical audio packets but different headers.
std::vector<std::uint8_t> make_fake_ogg(std::uint32_t serial, std::uint8_t audio_fill,
                                        std::uint64_t granule_base)
{
    std::vector<std::uint8_t> bytes;
    std::uint32_t sequence = 0;

    const auto append_page = [&](const std::vector<std::vector<std::uint8_t>>& packets,
                                 std::uint64_t granule) {
        std::vector<std::uint8_t> page;
        page.insert(page.end(), {'O', 'g', 'g', 'S'});
        page.push_back(0);  // version
        page.push_back(0);  // header type: no continued packet, no BOS/EOS flag
        for (int i = 0; i < 8; ++i) {
            page.push_back(static_cast<std::uint8_t>(granule >> (i * 8)));
        }
        for (int i = 0; i < 4; ++i) {
            page.push_back(static_cast<std::uint8_t>(serial >> (i * 8)));
        }
        for (int i = 0; i < 4; ++i) {
            page.push_back(static_cast<std::uint8_t>(sequence >> (i * 8)));
        }
        ++sequence;
        // A real muxer's CRC covers the header including the serial, so a
        // different serial always yields a different CRC.
        const std::uint32_t crc = 0x00001000u + serial;
        for (int i = 0; i < 4; ++i) {
            page.push_back(static_cast<std::uint8_t>(crc >> (i * 8)));
        }
        page.push_back(static_cast<std::uint8_t>(packets.size()));
        for (const auto& packet : packets) {
            page.push_back(static_cast<std::uint8_t>(packet.size()));
        }
        for (const auto& packet : packets) {
            page.insert(page.end(), packet.begin(), packet.end());
        }
        bytes.insert(bytes.end(), page.begin(), page.end());
    };

    std::vector<std::uint8_t> identification(30, 0x00);
    std::memcpy(identification.data(), "\x01vorbis", 7);
    append_page({identification, std::vector<std::uint8_t>(20, 0x02),
                 std::vector<std::uint8_t>(40, 0x03)},
                0);

    for (int page = 0; page < 20; ++page) {
        const std::vector<std::uint8_t> packet(200, audio_fill);
        append_page({packet, packet}, granule_base + static_cast<std::uint64_t>(page) * 400);
    }
    return bytes;
}

void test_fingerprint_ogg()
{
    // The bug this guards: an OGG page carries the stream serial and a CRC over
    // its header, so re-muxing the same audio rewrites every header.  The audio
    // bytes are untouched.  Hashing the contiguous span from the first audio
    // byte would fold those headers in and split one track into two.
    const std::vector<std::uint8_t> ogg_a = make_fake_ogg(111, 0x33, 0);
    const std::vector<std::uint8_t> ogg_b = make_fake_ogg(999, 0x33, 1000);

    check(write_bytes("fp_ogg_a.ogg", ogg_a), "write fp_ogg_a.ogg");
    check(write_bytes("fp_ogg_b.ogg", ogg_b), "write fp_ogg_b.ogg");

    std::string fp_ogg_a;
    std::string fp_ogg_b;
    check(mp3::compute_fingerprint("fp_ogg_a.ogg", fp_ogg_a).ok(), "fingerprint ogg a");
    check(mp3::compute_fingerprint("fp_ogg_b.ogg", fp_ogg_b).ok(), "fingerprint ogg b");
    check_equal(fp_ogg_a, fp_ogg_b, "ogg page headers do not change the fingerprint");

    // Changing an audio byte still has to show up.
    const std::vector<std::uint8_t> ogg_c = make_fake_ogg(111, 0x34, 0);
    check(write_bytes("fp_ogg_c.ogg", ogg_c), "write fp_ogg_c.ogg");
    std::string fp_ogg_c;
    check(mp3::compute_fingerprint("fp_ogg_c.ogg", fp_ogg_c).ok(), "fingerprint ogg c");
    check(fp_ogg_a != fp_ogg_c, "ogg audio change changes the fingerprint");

    // The reported start is the first audio byte, which sits after the three
    // header packets at the start of the second page.
    mp3::AudioRange range;
    check(mp3::locate_audio_range("fp_ogg_a.ogg", range).ok(), "locate fake ogg");
    check(range.offset == 27 + 3 + 30 + 20 + 40 + 27 + 2, "ogg audio offset");
    check(range.length == static_cast<std::int64_t>(ogg_a.size()) - range.offset,
          "ogg audio length runs to end of file");

    std::remove("fp_ogg_a.ogg");
    std::remove("fp_ogg_b.ogg");
    std::remove("fp_ogg_c.ogg");
}

}  // namespace

int main()
{
    test_normalize_name();
    test_pinyin_key();
    test_work_key();
    test_sha256();
    test_fingerprint();
    test_fingerprint_ogg();

    if (g_failures != 0) {
        std::fprintf(stderr, "%d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("PASSED\n");
    return 0;
}
