/* 作用：按共同实际周期安排双路边沿；近邻边沿在误差范围内合并或移动。 */
#include "signal_timing.h"
#include <math.h>
#include <stdlib.h>

#define PHASE_SCALE 281474976710656ULL /* 2^48，供运行期整数乘法换算32位相位。 */
#define DUTY_ERROR_PP 2.0f
#define PHASE_ERROR_DEG 10.0f

static bool Edges(SignalTiming *t, const WaveType type[2])
{
    uint32_t all[4] = {0, t->high[0], t->shift, (t->shift+t->high[1])%t->period};
    unsigned n = 0;
    for (unsigned ch = 0; ch < 2; ++ch)
        if (type[ch] == WAVE_SQUARE) {
            all[n++] = ch == 0 ? 0 : t->shift;
            all[n++] = ch == 0 ? t->high[0] : (t->shift+t->high[1])%t->period;
        }
    for (unsigned i = 1; i < n; ++i) {
        uint32_t v=all[i]; unsigned j=i;
        while (j && all[j-1]>v) { all[j]=all[j-1]; --j; }
        all[j]=v;
    }
    t->count=0;
    for (unsigned i=0;i<n;++i)
        if (!t->count || all[i]!=t->edge[t->count-1]) t->edge[t->count++]=all[i];
    for (unsigned i=0;i<t->count;++i) {
        uint32_t next=i+1<t->count ? t->edge[i+1] : t->edge[0]+t->period;
        if (next-t->edge[i]<SIGNAL_MIN_TICKS) return false;
    }
    return true;
} /* Edges：排序、合并同刻边沿，并校验循环首尾的最短间隔。 */

bool SignalTiming_Build(SignalTiming *out, uint32_t timer_hz, float hz,
                        float phase_deg, const WaveType type[2], const float duty[2])
{
    if (!out || !type || !duty || !timer_hz || !isfinite(hz) || hz<1 || hz>200000 ||
        !isfinite(phase_deg) || phase_deg<0 || phase_deg>360) return false;
    SignalTiming base={0};
    /* N=round(Ftim/f)，两路共用舍入后的周期，避免长期相位漂移。 */
    base.period=(uint32_t)(timer_hz/(double)hz+0.5);
    if (base.period<4U*SIGNAL_MIN_TICKS) return false;
    base.shift=(uint32_t)(base.period*(double)phase_deg/360.0+0.5)%base.period;
    base.phase_rate=(PHASE_SCALE+base.period/2U)/base.period;
    for (unsigned ch=0;ch<2;++ch) {
        if ((unsigned)type[ch]>=WAVE_COUNT || !isfinite(duty[ch]) || duty[ch]<5 || duty[ch]>95)
            return false;
        base.high[ch]=(uint32_t)(base.period*(double)duty[ch]/100.0+0.5);
    }
    if (Edges(&base,type)) { *out=base;return true; }
    /* 最多31^3次有界搜索，仅前台改参数时执行，不在输出中断里搜索。
     * 以CH1起点为基准，限制占空比误差<=2个百分点、相位误差<=10度。
     * 该数字判据不替代示波器对模拟波形及考核误差口径的验收。 */
    int best=1000;
    for (int a=-15;a<=15;++a) for (int b=-15;b<=15;++b) for (int c=-15;c<=15;++c) {
        int score=abs(a)+2*abs(b)+abs(c);
        if (score>=best || fabsf(360.0f*b/base.period)>PHASE_ERROR_DEG) continue;
        int h0=(int)base.high[0]+a, h1=(int)base.high[1]+c;
        if (h0<(int)SIGNAL_MIN_TICKS || h1<(int)SIGNAL_MIN_TICKS ||
            h0>(int)(base.period-SIGNAL_MIN_TICKS) || h1>(int)(base.period-SIGNAL_MIN_TICKS)) continue;
        if (fabsf(100.0f*h0/base.period-duty[0])>DUTY_ERROR_PP ||
            fabsf(100.0f*h1/base.period-duty[1])>DUTY_ERROR_PP) continue;
        SignalTiming candidate=base;
        candidate.high[0]=(uint32_t)h0;candidate.high[1]=(uint32_t)h1;
        int64_t shift=(int64_t)base.shift+b;
        if (shift<0) shift+=base.period;
        candidate.shift=(uint32_t)shift%base.period;
        float error=360.0f*candidate.shift/base.period-phase_deg;
        if (error>180) error-=360;
        if (error< -180) error+=360;
        if (fabsf(error)>PHASE_ERROR_DEG) continue;
        if (Edges(&candidate,type)) { *out=candidate;best=score; }
    }
    return best!=1000;
} /* SignalTiming_Build：成功才返回完整计划，不可实现的组合交由调用者拒绝。 */
