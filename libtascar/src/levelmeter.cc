/*
 * This file is part of the TASCAR software, see <http://tascar.org/>
 *
 * Copyright (c) 2018 Giso Grimm
 * Copyright (c) 2019 Giso Grimm
 */
/*
 * TASCAR is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published
 * by the Free Software Foundation, either version 3 of the License,
 * or (at your option) any later version.
 *
 * TASCAR is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHATABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License, version 3 for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with TASCAR. If not, see <https://www.gnu.org/licenses/>.
 */

#include "levelmeter.h"
#include <algorithm>

TASCAR::levelmeter_t::levelmeter_t(float fs, float tc,
                                   levelmeter::weight_t weight, bool use_leq)
    : wave_t(fs * tc), w(weight), segment_length(fs * 0.125),
      segment_shift(0.5 * segment_length), num_segments(n / segment_shift - 1),
      i30(0.3 * num_segments), i50(0.5 * num_segments),
      i65(0.65 * num_segments), i95(0.95 * num_segments),
      i99(0.99 * num_segments), use_leq_(use_leq), bp(500.0, 4000.0, fs),
      bp_C(62.5, 4000.0, fs), flt_A(fs), int_lp({tc}, fs),
      max_lp(1, fs, {0.0f}, {tc})
{
}

void TASCAR::levelmeter_t::update(const TASCAR::wave_t& src)
{
  switch(w) {
  case TASCAR::levelmeter::Z:
    if(use_leq_)
      append(src);
    else
      for(uint32_t k = 0; k < src.n; ++k) {
        float d2 = src.d[k];
        d2 *= d2;
        int_ms = int_lp(0, d2);
        max_val = max_lp(0, d2);
      }
    break;
  case TASCAR::levelmeter::bandpass:
    if(use_leq_)
      for(uint32_t k = 0; k < src.n; ++k)
        append_sample(bp.filter(src.d[k]));
    else
      for(uint32_t k = 0; k < src.n; ++k) {
        float d2 = bp.filter(src.d[k]);
        d2 *= d2;
        int_ms = int_lp(0, d2);
        max_val = max_lp(0, d2);
      }
    break;
  case TASCAR::levelmeter::C:
    if(use_leq_)
      for(uint32_t k = 0; k < src.n; ++k)
        append_sample(bp_C.filter(src.d[k]));
    else
      for(uint32_t k = 0; k < src.n; ++k) {
        float d2 = bp_C.filter(src.d[k]);
        d2 *= d2;
        int_ms = int_lp(0, d2);
        max_val = max_lp(0, d2);
      }
    break;
  case TASCAR::levelmeter::A:
    if(use_leq_)
      for(uint32_t k = 0; k < src.n; ++k)
        append_sample(flt_A.filter(src.d[k]));
    else
      for(uint32_t k = 0; k < src.n; ++k) {
        float d2 = flt_A.filter(src.d[k]);
        d2 *= d2;
        int_ms = int_lp(0, d2);
        max_val = max_lp(0, d2);
      }
    break;
  }
}

void TASCAR::levelmeter_t::set_weight(levelmeter::weight_t weight)
{
  w = weight;
}

void TASCAR::levelmeter_t::get_rms_and_peak(float& rms, float& peak) const
{
  if(use_leq_) {
    rms = spldb();
    peak = maxabsdb();
  } else {
    rms = 10.0f * log10f(int_ms) - SPLREF;
    peak = 10.0f * log10f(max_val) - SPLREF;
  }
}

float TASCAR::levelmeter_t::get_rms_db() const
{
  if(use_leq_)
    return spldb();
  return 10.0f * log10f(int_ms) - SPLREF;
}

float TASCAR::levelmeter_t::get_ms() const
{
  if(use_leq_)
    return ms();
  return int_ms;
}

float TASCAR::levelmeter_t::get_rms() const
{
  if(use_leq_)
    return rms();
  return sqrtf(int_ms);
}

float TASCAR::levelmeter_t::get_peak_db() const
{
  if(use_leq_)
    return maxabsdb();
  return 10.0f * log10f(max_val) - SPLREF;
}

float TASCAR::levelmeter_t::get_peak() const
{
  if(use_leq_)
    return maxabs();
  return max_val;
}

void TASCAR::levelmeter_t::get_percentile_levels(float& q30, float& q50,
                                                 float& q65, float& q95,
                                                 float& q99) const
{
  if(num_segments) {
    std::vector<float> stlev(num_segments, 0);
    float* dseg(d);
    for(std::vector<float>::iterator it = stlev.begin(); it != stlev.end();
        ++it) {
      TASCAR::wave_t wseg(segment_length, dseg);
      *it = std::max(wseg.rms(), 1e-10f);
      dseg += segment_shift;
    }
    std::sort(stlev.begin(), stlev.end());
    q30 = 20.0 * log10(stlev[i30]) - SPLREF;
    q50 = 20.0 * log10(stlev[i50]) - SPLREF;
    q65 = 20.0 * log10(stlev[i65]) - SPLREF;
    q95 = 20.0 * log10(stlev[i95]) - SPLREF;
    q99 = 20.0 * log10(stlev[i99]) - SPLREF;
  } else {
    q30 = q50 = q65 = q95 = q99 = 0.0f;
  }
}

/*
 * Local Variables:
 * mode: c++
 * c-basic-offset: 2
 * indent-tabs-mode: nil
 * compile-command: "make -C .."
 * End:
 */
