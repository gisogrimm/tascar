/*
 * This file is part of the TASCAR software, see <http://tascar.org/>
 *
 * Copyright (C) 2026  Giso Grimm
 *
 * TASCAR is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published
 * by the Free Software Foundation, either version 3 of the License,
 * or (at your option) any later version.
 *
 * TASCAR is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with TASCAR.  If not, see <https://www.gnu.org/licenses/>.
 */

#include <tascar/errorhandling.h>
#include <tascar/sourcemod.h>

/*
  This plugin implements a source with a simple "spatial window",
  i.e., sound is radiated to the frontal direction, whereas other
  directions are completely blocked.

  Source plugins inherit from TASCAR::sourcemod_base_t.
 */
class sourceexample_t : public TASCAR::sourcemod_base_t {
public:
  class data_t : public TASCAR::sourcemod_base_t::data_t {
  public:
    data_t();
    double weight;
  };
  sourceexample_t(tsccfg::node_t xmlsrc);
  // read_source is the main rendering function, called for normal
  // receivers. For volumetric receivers, always an omni-directional
  // radiation pattern is assumed. This can be changed by implementing
  // the method read_source_diffuse() with the same interface as
  // read_source().
  bool read_source(TASCAR::pos_t& prel,
                   const std::vector<TASCAR::wave_t>& input,
                   TASCAR::wave_t& output, sourcemod_base_t::data_t*);
  void configure();
  // register OSC variables:
  void add_variables(TASCAR::osc_server_t* srv);
  TASCAR::sourcemod_base_t::data_t* create_state_data(double srate,
                                                      uint32_t fragsize) const;

private:
  double start_angle; //< start angle in radians
};

sourceexample_t::data_t::data_t() : weight(0) {}

sourceexample_t::sourceexample_t(tsccfg::node_t xmlsrc)
    : TASCAR::sourcemod_base_t(xmlsrc),
      start_angle(10 * DEG2RAD) // default value is 10 degrees
{
  // register XML variable:
  GET_ATTRIBUTE_DEG(start_angle, "starting angle");
}

// Implementation of TASCAR::receivermod_base_t::add_variables()
void sourceexample_t::add_variables(TASCAR::osc_server_t* srv)
{
  // register OSC variable:
  srv->add_double_degree("/start_angle", &start_angle);
}

bool sourceexample_t::read_source(TASCAR::pos_t& prel,
                                  const std::vector<TASCAR::wave_t>& input,
                                  TASCAR::wave_t& output,
                                  sourcemod_base_t::data_t* sd)
{
  data_t* d((data_t*)sd);
  // get the normalized relative position of the source:
  TASCAR::pos_t prel_norm(prel.normal());
  // now, prel_norm.x is the cosine of the angular distance of the
  // source. Use a threshold:
  double start_cos(cos(start_angle));
  // calculate panning weight (as incremental values). weight is the
  // value which should be reached at the end of the chunk:
  double weight(prel_norm.x > start_cos);
  double dweight((weight - d->weight) * t_inc);
  // apply panning:
  uint32_t N(output.size());
  for(uint32_t k = 0; k < N; ++k)
    output[k] = input[0][k] * (d->weight += dweight);
  return false;
}

void sourceexample_t::configure()
{
  // this source model requires exactly one audio channel:
  if(n_channels != 1)
    throw TASCAR::ErrMsg(
        "his source model requires one input channel, received " +
        TASCAR::to_string(n_channels) + ".");
}

TASCAR::sourcemod_base_t::data_t*
sourceexample_t::create_state_data(double srate, uint32_t fragsize) const
{
  return new data_t();
}

REGISTER_SOURCEMOD(sourceexample_t);

/*
 * Local Variables:
 * mode: c++
 * c-basic-offset: 2
 * indent-tabs-mode: nil
 * compile-command: "make -C .."
 * End:
 */
