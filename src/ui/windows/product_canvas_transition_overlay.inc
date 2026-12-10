    if (effect_layout.transition) {
      using Symbol = renderer::ParameterHandleSymbol;
      constexpr std::array symbols{Symbol::radius,Symbol::width,Symbol::axes_xy,
          Symbol::rotation,Symbol::size_xy,Symbol::count};
      for (std::size_t i=0;i<effect_layout.count;++i) {
        const auto role=static_cast<unsigned>(effect_layout.handles[i])-static_cast<unsigned>(TransformHandle::transition_progress);
        overlay.effect_symbols[i]=symbols[role];
        if (hovered_handle_ == effect_layout.handles[i]) overlay.effect_hovered_handle=static_cast<std::uint8_t>(i+1);
      }
    }
