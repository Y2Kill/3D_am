#pragma once

namespace CLI { class App; }

void add_metadata_commands(CLI::App&, bool& json, bool& verbose, int& exit_code);
