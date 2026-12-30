#include "am/processing/geometry/model.hpp"

#include "am/processing/geometry/stl.hpp"
#include "obj.hpp"
#include "ply.hpp"

namespace am::geometry {
Result<Mesh> read_model(std::string_view type, const formats::ReadFn& read,
                        std::optional<std::uint64_t> total_size, const ModelLimits& limits,
                        std::stop_token stop) {
  switch (model_format(type)) {
    case ModelFormat::stl: return read_stl(read, total_size, limits, stop);
    case ModelFormat::ply: return detail::read_ply(read, total_size, limits, stop);
    case ModelFormat::obj: return detail::read_obj(read, total_size, limits, stop);
    default: return Error::make(Errc::unsupported, "Unsupported model type").id("am.unsupported");
  }
}
}  // namespace am::geometry
