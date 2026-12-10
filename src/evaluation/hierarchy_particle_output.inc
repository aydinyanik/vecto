        if (physics_particles_) {
          const auto found = std::ranges::find(*physics_particles_,node,&ParticleFrame::owner);
          if (found != physics_particles_->end()) {
            const auto graph = graph_evaluation_.particles.find(node.text());
            auto output = particle_draw_items(document,*parent_generate,*found,owner,node_paint_visible,
                graph == graph_evaluation_.particles.end() ? nullptr : graph->second.get(),
                quality_ != EvaluationQuality::final);
            if (!output.complete) {
              warning = EvaluationWarning{node,output.warning.value_or("Particle output is incomplete"),true};
              return {};
            }
            if (output.warning) set_nonfatal({node,*output.warning,false});
            items = std::move(output.items);
            select_generated_instances(items,*parent_generate);
            ++update.generate_evaluations;
            update.scene_items_rebuilt += items.size();
          }
        }
