#include "am/application/metadata_service.hpp"
#include "am/services/catalog/indexer.hpp"

namespace am::application {
Result<metadata::Json> edit_metadata(const std::filesystem::path& root, const metadata::Request& request,
                                    metadata::Json* current) {
  library::OpenOptions options;
  if (request.action == "list" || request.action == "dict-list" || request.action == "tree-list")
    options.mode = library::Mode::read_only;
  auto catalog = catalog::Catalog::open(root, options);
  if (!catalog) return catalog.error();
  return metadata::Service(*catalog).execute(request, current);
}
}
