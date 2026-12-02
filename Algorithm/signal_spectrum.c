/* 作用：FFT找候选频率，再用相位折叠一致性排除窄方波的谐波和混叠峰。 */
#include "signal_spectrum.h"
#include <math.h>
#include <string.h>

#define TWO_PI 6.28318530718f
#define PHASE_BINS 64U
#define MAX_CANDIDATES 24U
#define MAX_INPUT_HZ 220000.0f
#define MIN_COHERENCE 0.72f
#define REFINE_STEPS 20U

static float real[SPECTRUM_POINTS], imag[SPECTRUM_POINTS];
static const uint16_t *source;
static float rate, mean, energy, peaks[MAX_CANDIDATES], peak_power[MAX_CANDIDATES];
static unsigned length, candidate_count, candidate, refinement;
static float best_score, best_frequency;
static bool square_wave;
static uint16_t minimum, maximum;

__attribute__((optimize("O2")))
void Spectrum_Begin(const uint16_t *samples, float sample_hz, bool square)
{
    source=samples;rate=sample_hz;square_wave=square;
    mean=0;energy=0;minimum=4095;maximum=0;
    for (unsigned i=0;i<SPECTRUM_POINTS;++i) {
        mean+=samples[i];
        if (samples[i]<minimum) minimum=samples[i];
        if (samples[i]>maximum) maximum=samples[i];
    }
    mean/=SPECTRUM_POINTS;
    for (unsigned i=0,j=0;i<SPECTRUM_POINTS;++i) {
        float value=samples[i]-mean;
        energy+=value*value;
        /* Hann窗降低频谱泄漏；FFT先按位反序排列。 */
        real[j]=value*(0.5f-0.5f*cosf(TWO_PI*i/(SPECTRUM_POINTS-1U)));
        imag[j]=0;
        unsigned bit=SPECTRUM_POINTS/2U;
        while (j&bit) { j^=bit;bit>>=1; }
        j^=bit;
    }
    length=2;candidate_count=0;candidate=0;refinement=0;
    best_score=0;best_frequency=0;
} /* Spectrum_Begin：保留原始数据供相位折叠，FFT只用于提出实测候选。 */

static float Power(unsigned index)
{
    return real[index]*real[index]+imag[index]*imag[index];
} /* Power：计算一个FFT频点的功率。 */

__attribute__((optimize("O2")))
static void FindCandidates(void)
{
    for (unsigned i=2;i+1U<SPECTRUM_POINTS/2U;++i) {
        float hz=i*rate/SPECTRUM_POINTS;
        if (hz>MAX_INPUT_HZ) break;
        float p=Power(i);
        if (p<=Power(i-1U) || p<Power(i+1U)) continue;
        unsigned slot=candidate_count;
        if (slot==MAX_CANDIDATES) {
            slot=0;
            for (unsigned k=1;k<MAX_CANDIDATES;++k)
                if (peak_power[k]<peak_power[slot]) slot=k;
            if (p<=peak_power[slot]) continue;
        } else ++candidate_count;
        /* 对数谱峰插值得到候选，随后以原始采样验证周期。 */
        float a=logf(fmaxf(Power(i-1U),1e-20f)),b=logf(fmaxf(p,1e-20f));
        float c=logf(fmaxf(Power(i+1U),1e-20f)),d=a-2*b+c;
        float offset=fabsf(d)>1e-8f ? 0.5f*(a-c)/d : 0;
        if (fabsf(offset)>0.5f) offset=0;
        peaks[slot]=(i+offset)*rate/SPECTRUM_POINTS;peak_power[slot]=p;
    }
} /* FindCandidates：扫描全有效频带，不将设定频率作为测量结果。 */

__attribute__((optimize("O2")))
static float Fold(float hz, float *bins)
{
    float sums[PHASE_BINS]={0};
    uint16_t counts[PHASE_BINS]={0};
    uint32_t step=(uint32_t)((double)hz/rate*4294967296.0+0.5),phase=0;
    for (unsigned i=0;i<SPECTRUM_POINTS;++i) {
        unsigned bin=phase>>(32U-6U);
        sums[bin]+=source[i]-mean;++counts[bin];
        phase+=step;
    }
    /* 一致性=相位分组解释的能量/总去直流能量。
     * 错误谐波会将不同周期位置混入同一组，降低一致性。 */
    float explained=0;
    unsigned covered=0;
    for (unsigned i=0;i<PHASE_BINS;++i) {
        if (counts[i]) {
            explained+=sums[i]*sums[i]/counts[i];++covered;
            if (bins) bins[i]=mean+sums[i]/counts[i];
        } else if (bins) bins[i]=mean;
    }
    if (covered<PHASE_BINS*3U/4U || energy<1) return 0;
    return fminf(explained/energy,1.0f);
} /* Fold：多个真实周期聚合后验证频率，而非直接数可能漏掉的窄脉冲。 */

static bool FlatTop(float hz)
{
    float bins[PHASE_BINS];
    Fold(hz,bins);
    float margin=fmaxf(2.0f,(maximum-minimum)*0.01f);
    unsigned high=0,low=0,longest=0;
    for (unsigned i=0;i<2U*PHASE_BINS;++i) {
        float value=bins[i%PHASE_BINS];
        high=value>=maximum-margin ? high+1U : 0;
        low=value<=minimum+margin ? low+1U : 0;
        if (high>longest) longest=high;
        if (low>longest) longest=low;
    }
    return longest>PHASE_BINS*0.16f;
} /* FlatTop：按相位重建后检查非方波长平顶，不受每周期实时样点数限制。 */

__attribute__((optimize("O2")))
bool Spectrum_Process(SpectrumResult *result)
{
    if (length<=SPECTRUM_POINTS) {
        float angle=-TWO_PI/length, sr=cosf(angle),si=sinf(angle);
        for (unsigned start=0;start<SPECTRUM_POINTS;start+=length) {
            float wr=1,wi=0;
            for (unsigned j=0;j<length/2U;++j) {
                unsigned a=start+j,b=a+length/2U;
                float br=real[b]*wr-imag[b]*wi,bi=real[b]*wi+imag[b]*wr;
                real[b]=real[a]-br;imag[b]=imag[a]-bi;
                real[a]+=br;imag[a]+=bi;
                float next=wr*sr-wi*si;wi=wr*si+wi*sr;wr=next;
            }
        }
        length*=2U;
        return false;
    }
    if (length==2U*SPECTRUM_POINTS) {
        FindCandidates();length*=2U;
        return false;
    }
    if (candidate<candidate_count) {
        /* 每次只检验一个候选微调点，留出UI扫描时间。 */
        float hz=peaks[candidate]+((int)refinement-(int)REFINE_STEPS/2)*
                 (0.01f*rate/SPECTRUM_POINTS);
        if (hz>0 && hz<MAX_INPUT_HZ) {
            float score=Fold(hz,NULL);
            if (score>best_score) { best_score=score;best_frequency=hz; }
        }
        if (++refinement>REFINE_STEPS) { refinement=0;++candidate; }
        return false;
    }
    *result=(SpectrumResult){best_frequency,best_score,
                             best_score>=MIN_COHERENCE && maximum-minimum>=24U,false};
    if (result->periodic && !square_wave) result->clipped=FlatTop(best_frequency);
    return true;
} /* Spectrum_Process：返回实测候选中的最佳周期及置信度。 */
