#pragma once
#include <functional>
#include <stop_token>
#include <string>
#include <vector>

namespace CLI {
class App;
}

void add_metadata_commands(CLI::App&, bool& json, bool& verbose, int& exit_code,
                           std::function<void(std::function<void(std::stop_token)>)> signals);
void bulk_lifecycle(const std::string&, const std::string&, const std::vector<std::string>&, const std::string&, bool,
                    bool, bool, bool, int&, std::stop_token);
