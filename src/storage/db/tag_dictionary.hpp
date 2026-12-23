#pragma once

#include "am/storage/db/sqlite.hpp"

namespace am::db {

// A projection lives only on the caller's connection. Backup planning can use
// it on an immutable source, without copying the rest of userdata or its WAL.
class TagDictionary {
 public:
  explicit TagDictionary(Connection& connection) : db_(connection) {}
  TagDictionary(const TagDictionary&) = delete;
  ~TagDictionary() {
    if (staged_) (void)db_.exec(cleanup);
  }

  bool staged() const { return staged_; }
  std::int64_t merged() const { return merged_; }

  Result<void> check_aliases() const {
    auto q = db_.prepare(
        "WITH destinations(alias,tag) AS (SELECT am_tag_key(alias),am_tag_key(tag) FROM tag_aliases "
        "UNION SELECT am_tag_key(tag),am_tag_key(tag) FROM tag_dict) "
        "SELECT alias,group_concat(tag,', ') FROM (SELECT alias,tag FROM destinations ORDER BY alias,tag) "
        "GROUP BY alias HAVING count(*)>1 ORDER BY alias");
    if (!q) return q.error();
    std::string detail;
    for (;;) {
      auto row = q->step();
      if (!row) return row.error();
      if (*row == Step::done) break;
      auto alias = q->text(0), targets = q->text(1);
      if (!alias) return alias.error();
      if (!targets) return targets.error();
      if (!detail.empty()) detail += "\n";
      detail += *alias + " -> " + *targets;
    }
    if (!detail.empty())
      return Error::make(Errc::conflict, "Conflicting tag aliases", std::move(detail)).id("am.metadata.alias_conflict");
    return {};
  }

  Result<void> stage() {
    // The rows themselves identify old dictionaries, including a v1 backup
    // restored after an earlier conversion. A canonical dictionary needs no DML.
    {
      auto q = db_.prepare("SELECT 1 FROM tag_dict WHERE tag<>am_tag_key(tag) UNION ALL "
                           "SELECT 1 FROM tag_aliases WHERE alias<>am_tag_key(alias) OR alias IN (SELECT tag FROM tag_dict) LIMIT 1");
      if (!q) return q.error();
      auto row = q->step();
      if (!row) return row.error();
      if (*row == Step::done) return {};
    }
    if (auto ok = check_aliases(); !ok) return ok;
    staged_ = true;
    auto result = db_.exec(R"sql(
      CREATE TEMP TABLE normalized_tag_dict AS
        SELECT k AS tag,display,color,created_at FROM (
          SELECT am_tag_key(tag) k,display,color,created_at,
            row_number() OVER (PARTITION BY am_tag_key(tag) ORDER BY created_at,tag) pos
          FROM main.tag_dict) WHERE pos=1;
      CREATE UNIQUE INDEX temp.normalized_dict_key ON normalized_tag_dict(tag);
      CREATE TEMP TABLE normalized_tag_aliases AS
        SELECT DISTINCT am_tag_key(alias) AS alias,am_tag_key(tag) AS tag FROM main.tag_aliases
        WHERE am_tag_key(alias)<>am_tag_key(tag);
      CREATE UNIQUE INDEX temp.normalized_alias_key ON normalized_tag_aliases(alias);
      CREATE TEMP TABLE normalized_tag_relations AS
        SELECT a AS tag_a,b AS tag_b,kind,status,source,created_at FROM (
          SELECT am_tag_key(tag_a) a,am_tag_key(tag_b) b,kind,status,source,created_at,
            row_number() OVER (PARTITION BY am_tag_key(tag_a),am_tag_key(tag_b),kind
                               ORDER BY created_at,tag_a,tag_b) pos
          FROM main.tag_relations) WHERE pos=1;
      CREATE UNIQUE INDEX temp.normalized_relation_key ON normalized_tag_relations(tag_a,tag_b,kind);
    )sql");
    if (!result) return result;
    auto count = db_.prepare("SELECT (SELECT count(*) FROM tag_dict)-(SELECT count(*) FROM normalized_tag_dict)");
    if (!count) return count.error();
    auto row = count->step();
    if (!row) return row.error();
    merged_ = count->integer(0);
    return {};
  }

  // The owner holds BEGIN IMMEDIATE across both stage() and apply().
  Result<void> apply() {
    if (!staged_) return {};
    auto result = db_.exec(
        "DELETE FROM tag_relations; DELETE FROM tag_aliases; DELETE FROM tag_dict;"
        "INSERT INTO tag_dict(tag,display,color,created_at) SELECT * FROM normalized_tag_dict;"
        "INSERT INTO tag_aliases(alias,tag) SELECT * FROM normalized_tag_aliases;"
        "INSERT INTO tag_relations(tag_a,tag_b,kind,status,source,created_at) SELECT * FROM normalized_tag_relations;");
    if (!result) return result;
    return clear();
  }

  Result<void> clear() {
    auto result = db_.exec(cleanup);
    if (result) staged_ = false;
    return result;
  }

 private:
  static constexpr auto cleanup = "DROP TABLE IF EXISTS temp.normalized_tag_relations;"
                                  "DROP TABLE IF EXISTS temp.normalized_tag_aliases;"
                                  "DROP TABLE IF EXISTS temp.normalized_tag_dict;";
  Connection& db_;
  bool staged_ = false;
  std::int64_t merged_ = 0;
};
}  // namespace am::db
