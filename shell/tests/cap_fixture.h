/* cap_fixture.h — a deterministic cap-hit fixture for the FEAT-001 shell
 * assertions that pinned bit 0 on `truncated.pst`.
 *
 * FEAT-002 D-103 narrowed bit 0 to cap-truncation, so the short-read fixture is
 * now DAMAGED (bit 1) and no longer raises the warning banner. The warning-role
 * coverage those tests carried therefore needs a file that really hits the
 * §5.1 NODE_CAP. This mirrors `build_chain_fixture` in tests/structure_walk.rs:
 * a 12 000-folder chain in which every child reference resolves, so the walk
 * stops on the node cap — bit 0 set, bit 1 clear, 9 999 folders delivered.
 * Nothing is added to the committed corpus; the file lives in a QTemporaryDir.
 */
#ifndef CAP_FIXTURE_H
#define CAP_FIXTURE_H

#include <QTemporaryDir>
#include <QString>

#include <cstdint>
#include <fstream>
#include <vector>

namespace cap_fixture {

constexpr std::size_t kChain = 12000;  // more than NODE_CAP (10 000 incl. root)
constexpr std::uint64_t kRootNode = 544;
constexpr std::uint64_t kBase = 592;
constexpr std::size_t kBlock = 128;

void u64(std::vector<unsigned char>& out, std::uint64_t v) {
    for (int i = 0; i < 8; ++i) {
        out.push_back(static_cast<unsigned char>((v >> (8 * i)) & 0xff));
    }
}

void u32(std::vector<unsigned char>& out, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) {
        out.push_back(static_cast<unsigned char>((v >> (8 * i)) & 0xff));
    }
}

void u16(std::vector<unsigned char>& out, std::uint16_t v) {
    for (int i = 0; i < 2; ++i) {
        out.push_back(static_cast<unsigned char>((v >> (8 * i)) & 0xff));
    }
}

/* Writes the chain under `dir` and returns its path; empty on write failure. */
QString path(QTemporaryDir& dir) {
    const QString file = dir.path() + "/cap-chain.pst";
    std::vector<unsigned char> out;
    out.reserve(512 + 32 + 48 + kChain * kBlock);

    /* Header: magic, version, pad byte, recognized format GUID (D-101). */
    out.insert(out.end(), {'P', 'S', 'T'});
    u32(out, 0x00000013u);
    out.resize(8, 0);
    out.push_back(0xB8);
    out.push_back(0x06);
    out.resize(512, 0);

    /* NAFR: id, refcount, pad, root btree reference. */
    u64(out, 1);
    u32(out, 1);
    u32(out, 0);
    u64(out, kRootNode);
    u64(out, 0);

    /* Root container: one child, at kBase. */
    u64(out, 0);
    u32(out, 3);
    u32(out, 0);
    u32(out, 0);
    u32(out, 0);
    u64(out, kBase);
    u64(out, 0);
    u64(out, 0);

    for (std::size_t i = 0; i < kChain; ++i) {
        const std::uint64_t node = kBase + kBlock * i;
        /* NPTR: id, btree ref, name ref, entry count. */
        u64(out, i + 1);
        u64(out, node + 32);
        u64(out, node + 80);
        u32(out, 1);
        u32(out, 0);
        /* Class-3 folder node: one child (the next link), or none. */
        u64(out, i + 1);
        u32(out, 3);
        u32(out, 0);
        u32(out, 1);
        u32(out, 0);
        u64(out, i + 1 < kChain ? kBase + kBlock * (i + 1) : 0);
        u64(out, 0);
        u64(out, 0);
        /* Class-10 name record: "f". */
        u64(out, i + 1);
        u32(out, 10);
        u32(out, 0);
        u32(out, 1);
        u32(out, 0);
        u16(out, 0x0066);
        out.resize(out.size() + 22, 0);
    }

    std::ofstream stream(file.toStdString(), std::ios::binary);
    if (!stream) {
        return QString();
    }
    stream.write(reinterpret_cast<const char*>(out.data()),
                 static_cast<std::streamsize>(out.size()));
    return stream.good() ? file : QString();
}

}  // namespace cap_fixture

#endif  // CAP_FIXTURE_H
