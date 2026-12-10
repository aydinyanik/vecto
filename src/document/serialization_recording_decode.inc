          if (overlay.kind==RecordingOverlayKind::cursor) {
            // The switches and numbers are fields of the group record.
            const auto* c=r->member("cleanup"); auto& cleanup=overlay.cleanup;
            if (!c || c->kind!=Json::Kind::object) return invalid("Invalid recording cleanup");
            const auto* order=c->member("order"); const auto* pins=c->member("pins");
            if (!order || order->kind!=Json::Kind::array || order->array.size()>2 ||
                !pins || pins->kind!=Json::Kind::array || pins->array.size()>4096) return invalid("Invalid cleanup stack or pins");
            for (const auto& item:order->array) {
              if (item.kind!=Json::Kind::string || (item.string!="jitter" && item.string!="smooth")) return invalid("Invalid cleanup operation");
              cleanup.order.push_back(item.string=="jitter" ? RecordingCleanupKind::jitter : RecordingCleanupKind::smooth);
            }
            for (const auto& item:pins->array) {
              if (item.kind!=Json::Kind::number || !std::isfinite(item.number) || item.number<1 ||
                  item.number>9007199254740991. || std::floor(item.number)!=item.number) return invalid("Invalid recording pin ID");
              cleanup.pins.push_back(static_cast<std::uint64_t>(item.number));
            }
            if (const auto* range=c->member("range")) {
              cleanup.range.emplace();
              if (!read_number(*range,"first",cleanup.range->first,error) || !read_number(*range,"last",cleanup.range->last,error)) return invalid(error);
            }
          }
