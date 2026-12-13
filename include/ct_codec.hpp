#pragma once

#include "profile.hpp"

#include <string>

namespace offsync {

bool import_ct_file(const std::string& ct_path, const std::string& process_override, Profile& out_profile, std::string& error);

bool export_ct_file(const std::string& ct_path, const Snapshot& snapshot, std::string& error);

}
