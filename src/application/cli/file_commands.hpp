#pragma once
#include <functional>
#include <stop_token>
#include <string>
#include <vector>

namespace CLI {
class App;
}

void add_file_commands(CLI::App&, bool& json, bool& verbose, int& exit_code,
                           std::function<void(std::function<void(std::stop_token)>)> signals);
void add_axis_commands(CLI::App&, bool& json, bool& verbose, int& exit_code,
                       std::function<void(std::function<void(std::stop_token)>)> signals);
