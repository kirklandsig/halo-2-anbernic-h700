/* The producer owns serials until delivered. Never inspect a slot's GPU
 * state from this side. The end of the last matching draw is inclusive,
 * even when one game test spans several host draws or the ring wraps. */
static unsigned h2_test_end(unsigned long serial, unsigned start, unsigned end){
    if (!serial) return end;
    unsigned cursor=end;
    while(cursor!=start){
        if(tests[(cursor-1u)%TESTS].serial==serial)return cursor;
        --cursor;
    }
    return start;
}
