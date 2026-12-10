struct RopeSupport {Uuid body;Point target;bool before{},after{};};
std::vector<std::optional<RopeSupport>> rope_supports(const Document& doc,const RopeIntent& r,
    const PhysicsDefinition& def,const PathIntent& path,const std::vector<std::size_t>& anchors,
    const PhysicsDefinition::Rope& rope,const std::function<void(const std::string&)>& report) {
  std::vector<std::optional<RopeSupport>> result(rope.rest.size());
  const auto& contour=path.contours[0];
  for(const auto& a:r.attachments) {
    const auto tag=std::ranges::find(path.point_selection_tags,a.source_tag,&PointSelectionTag::id);
    if(tag==path.point_selection_tags.end()||tag->members.empty()) {report("Attachment source set is missing or empty; inactive");continue;}
    if(!a.each_member&&tag->members.size()!=1){report("Single attachment needs exactly one source member; inactive");continue;}
    std::string reason;const auto target=resolve_attachment(doc,def.world.artboard,a.target,reason);
    if(!target){report("Attachment inactive: "+reason);continue;}
    if(!a.target.owner||std::ranges::none_of(def.bodies,[&](const auto& b){return b.intent.owner==a.target.owner;})) {
      report("Attachment target collider is unavailable; inactive");continue;
    }
    const auto board_inv=inverse(affine_from(doc.find_artboard(def.world.artboard)->transform));
    const auto target_matrix=compose(*board_inv,*doc.world_matrix(*a.target.owner));
    auto staged=result;bool valid=true;
    for(const auto& id:tag->members) {
      const auto member=std::ranges::find(a.members,id,&RopeAttachmentMember::anchor);
      const auto anchor=std::ranges::find(contour.anchors,id,&PathAnchorIntent::id);
      if(member==a.members.end()||anchor==contour.anchors.end()) {reason="Source membership changed; reassign to capture its offsets";valid=false;break;}
      const auto i=std::size_t(anchor-contour.anchors.begin()),knot=anchors[i];
      bool before=i>0,after=i<contour.segments.size();
      if(member->segment) {
        before=before&&contour.segments[i-1]==*member->segment;
        after=after&&contour.segments[i]==*member->segment;
        if(!before&&!after){reason="Captured support segment is no longer incident; reassign its side";valid=false;break;}
      }
      if(rope.pinned[knot]||staged[knot]) {reason="Conflicting World pin or body attachment; remove the other assignment";valid=false;break;}
      const auto offset=member->target_offset;
      staged[knot]=RopeSupport{*a.target.owner,
        {target->x+target_matrix.a*offset.x+target_matrix.c*offset.y,
         target->y+target_matrix.b*offset.x+target_matrix.d*offset.y},before,after};
      if(length(rope.rest[knot],staged[knot]->target)>.01)
        report("Separated attachment anchors: solver will pull them together; Each member captures the rest placement");
    }
    if(valid)result=std::move(staged);else report("Attachment inactive: "+reason);
  }
  return result;
}
