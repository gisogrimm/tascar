/*
 * This file is part of the TASCAR software, see <http://tascar.org/>
 *
 * Copyright (c) 2019 Giso Grimm
 * Copyright (c) 2021 Giso Grimm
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

#include "glabsensorplugin.h"
#include <chrono>
#include <thread>

using namespace TASCAR;

class emergencybutton_t : public sensorplugin_drawing_t {
public:
  emergencybutton_t(const TASCAR::sensorplugin_cfg_t& cfg);
  ~emergencybutton_t();
  void add_variables(TASCAR::osc_server_t* srv);
  void draw(const Cairo::RefPtr<Cairo::Context>& cr, double width,
            double height);
  void update(double time);

private:
  void execute_command(const std::string& cmd, const std::string& warn_msg);
  void service();
  double uptime = 0.0;
  std::thread srv;
  std::atomic<bool> run_service = true;
  std::chrono::steady_clock::time_point ltime;
  std::atomic<bool> active{true};
  bool prev_active = true;
  double timeout = 1.0;
  std::string on_timeout;
  std::string on_alive;
  double startlock = 5.0;
  std::string path = "/noemergency";
};

int osc_update(const char*, const char* types, lo_arg** argv, int argc,
               lo_message, void* user_data)
{
  if(user_data && (argc == 1) && (types[0] == 'f'))
    ((emergencybutton_t*)user_data)->update(argv[0]->f);
  return 0;
}

emergencybutton_t::emergencybutton_t(const sensorplugin_cfg_t& cfg)
    : sensorplugin_drawing_t(cfg), ltime(std::chrono::steady_clock::now())
{
  GET_ATTRIBUTE(timeout, "s", "Timeout after which an emergency is detected");
  GET_ATTRIBUTE(startlock, "s",
                "Lock detecting at start for this amount of time");
  GET_ATTRIBUTE(on_timeout, "", "Command to be executed on timeout");
  GET_ATTRIBUTE(on_alive, "",
                "Command to be executed when sensor is alive again");
  GET_ATTRIBUTE(path, "", "OSC path on which messages are arriving");
  srv = std::thread(&emergencybutton_t::service, this);
}

emergencybutton_t::~emergencybutton_t()
{
  run_service = false;
  srv.join();
}

void emergencybutton_t::execute_command(const std::string& cmd,
                                        const std::string& warn_msg)
{
  if(cmd.empty())
    return;
  std::thread([this, cmd, warn_msg]() {
    if(system(cmd.c_str()) < 0) {
      add_warning(warn_msg);
    }
  }).detach();
}

void emergencybutton_t::service()
{
  ltime = std::chrono::steady_clock::now() +
          std::chrono::duration_cast<std::chrono::steady_clock::duration>(
              std::chrono::duration<double>(startlock));
  while(run_service) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    auto now = std::chrono::steady_clock::now();
    std::chrono::duration<double> diff = now - ltime;

    if(diff.count() > timeout && active) {
      active = false;
      execute_command(on_timeout, "on_timeout command failed.");
    }
    if(active && (prev_active == false)) {
      execute_command(on_alive, "on_alive command failed.");
    }
    prev_active = active;
  }
}

void emergencybutton_t::add_variables(TASCAR::osc_server_t* srv)
{
  srv->set_variable_owner("glabsensor_emergency");
  srv->set_prefix("");
  srv->add_method(path, "f", &osc_update, this);
  srv->unset_variable_owner();
}

void emergencybutton_t::update(double t)
{
  uptime = t;
  ltime = std::chrono::steady_clock::now();
  alive();
  active = true;
}

void emergencybutton_t::draw(const Cairo::RefPtr<Cairo::Context>& cr,
                             double width, double height)
{
  char ctmp[256];
  ctmp[255] = 0;
  snprintf(ctmp, 255, "%1.1f", uptime);
  cr->move_to(0.1 * width, 0.5 * height);
  cr->show_text(ctmp);
  cr->stroke();
}

REGISTER_SENSORPLUGIN(emergencybutton_t);

/*
 * Local Variables:
 * mode: c++
 * c-basic-offset: 2
 * indent-tabs-mode: nil
 * compile-command: "make -C .."
 * End:
 */
