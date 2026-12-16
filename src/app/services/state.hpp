#pragma once

#include <string>
#include <string_view>
#include <utility>

#include <boost/container/flat_map.hpp>

#include "lib/util/atomic_file.hpp"
#include "lib/util/dynamic.hpp"
#include "lib/util/serialization.hpp"
#include "lib/util/smart_ptr.hpp"

#include "lib/logging.hpp"

namespace otto::services {

  struct StateManager {
    StateManager(std::filesystem::path path) : file_path_(std::move(path)) {}

    void add(std::string key, util::DynSerializable ser)
    {
      serializers_.try_emplace(std::move(key), std::move(ser));
    }

    bool remove(const std::string& key)
    {
      auto found = serializers_.find(key);
      if (found == serializers_.end()) return false;
      serializers_.erase(found);
      return true;
    }

    /// The state as the text of the state file. Call it on the thread that owns the state (the logic thread).
    [[nodiscard]] std::string dump() const
    {
      return util::serialize(*this).dump(4) + "\n";
    }

    /// Write `text` (from `dump()`) to the state file, unless it is what the last write put there.
    /// The write is atomic, so a power cut keeps the previous state file. Returns true when it wrote the file.
    bool write_if_changed(std::string text)
    {
      if (text == last_written_) return false;
      if (!util::write_file_atomically(file_path_, text)) return false;
      last_written_ = std::move(text);
      return true;
    }

    void write_to_file()
    {
      write_if_changed(dump());
    }

    void read_from_file()
    {
      if (!std::filesystem::exists(file_path_)) {
        LOGW("State file {} not found", file_path_);
        return;
      }
      try {
        util::deserialize_from(json::parse_file(file_path_), *this);
      } catch (json::value::parse_error& e) {
        LOGW("State file parse error!");
        LOGW("{}", e.what());
        auto corrupt = file_path_;
        corrupt += ".corrupt";
        std::filesystem::rename(file_path_, corrupt);
        LOGW("State file has been backed up as {}", corrupt);
      }
    }

    void visit(util::AVisitorOf<util::DynSerializable> auto&& visitor)
    {
      for (auto& [k, v] : serializers_) visitor(k, v);
    }
    void visit(util::AVisitorOf<util::DynSerializable> auto&& visitor) const
    {
      for (const auto& [k, v] : serializers_) visitor(k, v);
    }

  private:
    boost::container::flat_map<std::string, util::DynSerializable> serializers_;
    std::filesystem::path file_path_;
    std::string last_written_;
  };

} // namespace otto::services
