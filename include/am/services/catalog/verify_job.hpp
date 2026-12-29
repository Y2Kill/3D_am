#pragma once
#include "am/jobs/executor.hpp"
namespace am::catalog {
class Catalog;
// Library maintenance handlers share one open catalog and its owner lock.
Result<void> register_rebuild_job(jobs::HandlerRegistry&, Catalog&, std::string device,
                                  std::function<void(const Error&)> failure = {}, bool exclusive = false,
                                  std::function<void(std::size_t, std::stop_token)> progress = {});
Result<void> register_verify_job(jobs::HandlerRegistry&, Catalog&, std::string device,
                                 std::function<void(Error)> warning = {});
}  // namespace am::catalog
