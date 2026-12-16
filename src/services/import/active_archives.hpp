#pragma once
#include <set>
#include "am/services/import/zip_execution.hpp"

namespace am::import::detail {
// Parent summaries precede child summaries in every validated plan.
inline std::set<std::size_t> active_archives(const PlanView& p,const PlanCandidate& c) {
  std::set<std::size_t> active;
  for(std::size_t ai=0;ai<p.archives().size();++ai) {
    const auto& a=p.archives()[ai];
    if(archive_node_decision(c,a.node).decision!=EntryDecision::include) continue;
    if(a.parent_entry) {
      const auto parent=p.archive_entries().at(*a.parent_entry).archive;
      if(active.contains(parent) && archive_entry_decision(p,c,*a.parent_entry).decision==EntryDecision::expand)
        active.insert(ai);
    } else {
      for(const auto& input:c.inputs) for(const auto& ref:input.objects)
        if(ref.node==a.node || (ref.volume_set && a.volume_set==c.volume_sets.at(*ref.volume_set).id))
          active.insert(ai);
    }
  }
  return active;
}
} // namespace am::import::detail
