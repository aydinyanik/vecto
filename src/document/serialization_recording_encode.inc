      stream << ",\n      \"recording\":{\"video\":\"" << escaped(r.video.text())
             << "\",\"kind\":\"" << (r.kind == RecordingOverlayKind::cursor ? "cursor" : "clicks") << '"';
      if (r.kind==RecordingOverlayKind::cursor) {
        const auto& c=r.cleanup;
        stream << ",\"cleanup\":{\"order\":[";
        for (std::size_t i=0;i<c.order.size();++i) stream << (i ? "," : "") << (c.order[i]==RecordingCleanupKind::jitter ? "\"jitter\"" : "\"smooth\"");
        stream << "],\"pins\":[";
        for (std::size_t i=0;i<c.pins.size();++i) stream << (i ? "," : "") << c.pins[i];
        stream << "]";
        if (c.range) stream << ",\"range\":{\"first\":" << decimal(c.range->first) << ",\"last\":" << decimal(c.range->last) << "}";
        stream << "}";
      }
      stream << "}";
