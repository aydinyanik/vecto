// Stable workgroup ranking for the LSD radix scatters (sort.comp, tiles.comp). The includer
// declares `shared uint prefix[4096]` and enables GL_KHR_shader_subgroup_ballot.
// With full subgroups whose per-subgroup digit counts fit `prefix`, the workgroup's 256
// elements are ordered by subgroup, then invocation, and ballots rank each digit. Otherwise
// one invocation ranks the block in lane order (no subgroup assumption; slow, but only a
// fallback).
bool radixBallots(uint bins){return gl_NumSubgroups*gl_SubgroupSize==256u && gl_NumSubgroups*bins<=4096u;}
// This invocation's element position within the block.
uint radixSlot(bool ballots){return ballots?gl_SubgroupID*gl_SubgroupSize+gl_SubgroupInvocationID:gl_LocalInvocationID.x;}
// Earlier elements of the block with digit `d` (below 2^bits; 2^bits marks no element). Call
// from uniform control flow with every invocation; uses prefix.
uint radixRank(uint d,uint bits,bool ballots){
  uint bins=1u<<bits,lane=gl_LocalInvocationID.x;
  if(ballots){
    uvec4 same=subgroupBallot(true);
    for(uint bit=0u;bit<=bits;++bit){
      bool set=((d>>bit)&1u)!=0u;uvec4 ballot=subgroupBallot(set);
      same&=set?ballot:~ballot;
    }
    uint below=subgroupBallotExclusiveBitCount(same);
    for(uint k=lane;k<gl_NumSubgroups*bins;k+=256u)prefix[k]=0u;
    barrier();
    if(d<bins && below==0u)prefix[gl_SubgroupID*bins+d]=subgroupBallotBitCount(same);
    barrier();
    // Exclusive totals of the earlier subgroups, digits spread over the invocations.
    for(uint digit=lane;digit<bins;digit+=256u){
      uint sum=0u;
      for(uint s=0u;s<gl_NumSubgroups;++s){uint value=prefix[s*bins+digit];prefix[s*bins+digit]=sum;sum+=value;}
    }
    barrier();
    return d<bins?prefix[gl_SubgroupID*bins+d]+below:0u;
  }
  prefix[lane]=d;
  for(uint k=lane;k<bins;k+=256u)prefix[256u+k]=0u;
  barrier();
  if(lane==0u)for(uint k=0u;k<256u;++k){uint digit=prefix[k];if(digit<bins){prefix[k]=prefix[256u+digit];++prefix[256u+digit];}}
  barrier();
  return d<bins?prefix[lane]:0u;
}
