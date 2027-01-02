/* The length in bytes of a piece of sound: upstream's later version of this function (its pull request #2554). The caller gives the
 * format, the channels and the sample rate in this order. */
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
typedef float real;
static long real_truncate(float v){return (long)v;}
static const long g_sound_sample_rate_table[3]={22050,44100,32000};
static const real g_sound_inverse_channel_count_table[3]={1.0f,.5f,1.0f};
static const real g_sound_samples_per_byte_table[5]={.5f,1.7777778f,.5f,.5f,1.0f};
static const long g_sound_block_size_table[5]={2,36,2,2,1};
static const long g_sound_channel_count_table[3]={1,2,1};

_Static_assert(sizeof(long)==4 && sizeof(real)==4,"H700 ARM hard-float target");
long restart1455(long,long,long,float) __asm__("?sound_format_duration_to_bytes..at....at..YIJJJJM..at..Z");
__attribute__((noinline)) long restart1455(long format, long channel_type, long sample_rate_index, real duration)
{
    if((unsigned long)format>=5u||(unsigned long)channel_type>=3u||(unsigned long)sample_rate_index>=3u){
        fprintf(stderr,"H2INVALID1455 %ld %ld %ld\n",format,channel_type,sample_rate_index);
        return 0;
    }
#ifndef CHECK_RESTART
    static _Thread_local unsigned requests;
    unsigned i=++requests;
    if(i<=12||!(i&255u))fprintf(stderr,"H2RESUME1455 %u %ld %ld %ld\n",i,format,channel_type,sample_rate_index);
#endif
	real block_count = 1.0f / g_sound_samples_per_byte_table[format] /
		g_sound_inverse_channel_count_table[channel_type] * (real)g_sound_sample_rate_table[sample_rate_index] *
		duration / (real)g_sound_block_size_table[format] / (real)g_sound_channel_count_table[channel_type];

	return g_sound_block_size_table[format] * g_sound_channel_count_table[channel_type] * real_truncate(block_count);
}
