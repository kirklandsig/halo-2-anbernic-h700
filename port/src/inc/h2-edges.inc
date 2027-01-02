// Inputs have already passed the finite XY and nonzero W checks.
// For mixed signs clipping can change the projection. Keep every such
// draw. For positive W, interpolation cannot cross a plane outside
// every vertex. Use the conservative rectangle starting at the origin
// and allow four original pixels for rounding and viewport scaling.
// Here in two steps, as a mesh may come in blocks: WAYS says in which ways all vertices so far are outside, 0 for none.
enum { OUTSIDE_BEHIND=16 };
static inline unsigned h2_outside_on(unsigned ways,const struct port_vertex_out *v,unsigned n,unsigned ends){
    const float right=(float)(ends&65535)+4.f,top=(float)(ends>>16)+4.f;
    for(unsigned i=0;i<n&&ways;i++)
        ways&=v[i].w<0?OUTSIDE_BEHIND:(v[i].x< -4.f)|((v[i].x>right)<<1)|((v[i].y< -4.f)<<2)|((v[i].y>top)<<3);
    return ways;
}
static int h2_outside(const struct port_vertex_out *v,unsigned n,unsigned ends){
    return n&&ends&&h2_outside_on(~0u,v,n,ends);
}
