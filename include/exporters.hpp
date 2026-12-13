#pragma once

#include "profile.hpp"

#include <string>
#include <vector>

namespace offsync {

bool export_hpp_file(const std::string& hpp_path, const Snapshot& snapshot, std::string& error);

bool export_json_snapshot(
    const std::string& json_path,
    const Snapshot& snapshot,
    const std::vector<DiffItem>& diffs,
    bool include_diff,
    std::string& error
);

bool load_snapshot(const std::string& json_path, Snapshot& out_snapshot, std::string& error);

std::vector<DiffItem> compute_diff(const Snapshot& previous, const Snapshot& current);

}
