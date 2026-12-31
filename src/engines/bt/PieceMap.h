// libtorrent piece / file state -> protocol-neutral ProgressMap and FileEntry lists.
#pragma once

#include <hxidm/types.h>

#include <libtorrent/bitfield.hpp>
#include <libtorrent/download_priority.hpp>
#include <libtorrent/file_storage.hpp>

#include <vector>

namespace hxidm::bt {

inline constexpr int kMaxCells = 200;

// Each cell covers ceil(pieces / cells) pieces; its level is the share of those pieces we have, 0..255.
ProgressMap downsample(const lt::typed_bitfield<lt::piece_index_t> &pieces, int maxCells = kMaxCells);

// Pad files are skipped; FileEntry::index is the libtorrent file index (what setFileWanted receives).
QList<FileEntry> fileEntries(const lt::file_storage &fs, const std::vector<std::int64_t> &progress,
                             const std::vector<lt::download_priority_t> &priorities);

} // namespace hxidm::bt
