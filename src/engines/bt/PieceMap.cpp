#include "PieceMap.h"

namespace hxidm::bt {

ProgressMap downsample(const lt::typed_bitfield<lt::piece_index_t> &pieces, int maxCells)
{
    const int count = pieces.size();
    ProgressMap map;
    if (count <= 0 || maxCells <= 0)
        return map;
    const int perCell = (count + maxCells - 1) / maxCells;
    map.cells = (count + perCell - 1) / perCell;
    map.levels.resize(map.cells);
    for (int cell = 0; cell < map.cells; ++cell) {
        const int first = cell * perCell;
        const int last = std::min(count, first + perCell);
        int have = 0;
        for (int p = first; p < last; ++p)
            have += pieces.get_bit(lt::piece_index_t(p)) ? 1 : 0;
        map.levels[cell] = char(have * 255 / (last - first));
    }
    return map;
}

QList<FileEntry> fileEntries(const lt::file_storage &fs, const std::vector<std::int64_t> &progress,
                             const std::vector<lt::download_priority_t> &priorities)
{
    QList<FileEntry> out;
    for (const lt::file_index_t i : fs.file_range()) {
        if (fs.pad_file_at(i))
            continue;
        const auto n = std::size_t(static_cast<int>(i));
        FileEntry e;
        e.index = static_cast<int>(i);
        e.path = QString::fromStdString(fs.file_path(i));
        e.size = fs.file_size(i);
        e.done = n < progress.size() ? progress[n] : 0;
        e.priority = n < priorities.size() ? int(static_cast<std::uint8_t>(priorities[n])) : 4;
        e.wanted = e.priority > 0;
        out.append(e);
    }
    return out;
}

} // namespace hxidm::bt
