/* License (GPL)
 *
 * Copyright (C) 2014,2015,2016,2017,2018  Giso Grimm
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License as
 * published by the Free Software Foundation, either version 3 of
 * the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, see <https://www.gnu.org/licenses/>.
 */
#ifndef LEVELMETER_H
#define LEVELMETER_H

#include "filterclass.h"
#include "tscconfig.h"

namespace TASCAR {

  /**
     \defgroup levels Level metering and calibration
  */

  /**
     \brief Level metering class

     \ingroup levels
   */
  class levelmeter_t : private TASCAR::wave_t {
  public:
    /**
       \param fs Audio sampling rate in Hz
       \param tc Time constant in seconds
       \param weight Frequency weighting type
     */
    levelmeter_t(float fs, float tc, levelmeter::weight_t weight, bool use_leq);
    /**
       Change meter weighting during runtime
     */
    void set_weight(levelmeter::weight_t weight);
    levelmeter::weight_t get_weight() const { return w; };
    /**
       \brief Add audio samples to level meter container
       \param src Audio samples
     */
    void update(const TASCAR::wave_t& src);
    /**
       \brief Return RMS and Peak values
       \retval rms RMS value in dB SPL
       \retval peak Peak value in dB
     */
    void get_rms_and_peak(float& rms, float& peak) const;
    float get_ms() const;
    float get_rms() const;
    float get_rms_db() const;
    float get_peak_db() const;
    float get_peak() const;
    /**
       \brief Return percentile levels, similar to ISMADHA standard for hearing
       aids analysis.
     */
    void get_percentile_levels(float& q30, float& q50, float& q65, float& g95,
                               float& q99) const;

  private:
    TASCAR::levelmeter::weight_t w;
    uint32_t segment_length;
    uint32_t segment_shift;
    uint32_t num_segments;
    uint32_t i30;
    uint32_t i50;
    uint32_t i65;
    uint32_t i95;
    uint32_t i99;
    bool use_leq_ = true;

  public:
    bandpass_t bp;

  private:
    bandpass_t bp_C;
    aweighting_t flt_A;
    o1flt_lowpass_t int_lp;
    o1_ar_filter_t max_lp;
    float int_ms = 0.0;
    float max_val = 0.0;
  };

} // namespace TASCAR

#endif

/*
 * Local Variables:
 * mode: c++
 * c-basic-offset: 2
 * indent-tabs-mode: nil
 * compile-command: "make -C .."
 * End:
 */
