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
#include "jackclient.h"
#include <chrono>
#include <jack/thread.h>
#include <thread>

using namespace TASCAR;

class jackstatus_t : public sensorplugin_base_t, public jackc_t {
public:
  jackstatus_t(const sensorplugin_cfg_t& cfg);
  virtual ~jackstatus_t() noexcept;
  void add_variables(TASCAR::osc_server_t* srv_);
  virtual int process(jack_nframes_t nframes,
                      const std::vector<float*>& inBuffer,
                      const std::vector<float*>& outBuffer);
  virtual void xrun_callback();

private:
  void execute_critical_command();
  void service();
  std::thread srv;
  std::atomic<bool> run_service = true;
  float warnload = 70.0f;
  float criticalload = 95.0f;
  uint32_t lxruns = 0;
  double f_xrun = 0.0;
  double maxxrunfreq = 0.1;
  std::chrono::steady_clock::time_point t_prev;
  double c1 = 0.9;
  int prio = -1;
  std::string oncritical;
  std::string pathstatus;
  std::string pathxrun;
  TASCAR::msg_t msg_status;
  TASCAR::msg_t msg_xrun;
  std::atomic<TASCAR::osc_server_t*> oscsrv = nullptr;
};

jackstatus_t::jackstatus_t(const sensorplugin_cfg_t& cfg)
    : sensorplugin_base_t(cfg), jackc_t("glabsensor_jackstatus"),
      t_prev(std::chrono::steady_clock::now()), msg_status("/status"),
      msg_xrun("/xrun")
{
  GET_ATTRIBUTE(warnload, "%", "CPU load threshold to display a warning.");
  GET_ATTRIBUTE(criticalload, "%",
                "CPU load threshold to display a critical state.");
  GET_ATTRIBUTE(maxxrunfreq, "Hz",
                "Frequency of under-/overruns for a critical state");
  GET_ATTRIBUTE(
      oncritical, "",
      "system command to be executed when critical threshold is reached");
  GET_ATTRIBUTE(pathstatus, "",
                "OSC path to report jack status (empty: no OSC reporting)");
  GET_ATTRIBUTE(pathxrun, "",
                "OSC path to report xruns (empty: no OSC reporting)");

  srv = std::thread(&jackstatus_t::service, this);
  prio = (jack_client_max_real_time_priority(jc));
  DEBUG(prio);
  lo_message_add_float(msg_status.msg, 0.0f);
  lo_message_add_float(msg_status.msg, 0.0f);
  jackc_t::activate();
}

void jackstatus_t::xrun_callback()
{
  if(!pathxrun.empty()) {
    auto srv = oscsrv.load();
    if(srv) {
      srv->dispatch_data_message(pathxrun.c_str(), msg_xrun.msg);
    }
  }
}

jackstatus_t::~jackstatus_t() noexcept
{
  jackc_t::deactivate();
  run_service = false;
  srv.join();
}

void jackstatus_t::add_variables(TASCAR::osc_server_t* srv_)
{
  oscsrv = srv_;
}

void jackstatus_t::execute_critical_command()
{
  if(oncritical.empty()) return;
  
  // Launch in a detached thread to avoid blocking the monitoring loop
  std::thread([this]() {
    int rv = system(oncritical.c_str());
    if(rv < 0) {
      add_warning("oncritical command failed.");
    }
  }).detach();
}

void jackstatus_t::service()
{
  if(prio > 5) {
    struct sched_param sp;
    memset(&sp, 0, sizeof(sp));
    sp.sched_priority = prio - 5;
    pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
  }
  while(run_service) {
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    // usleep(500000);
    float load(get_cpu_load());
    if(!pathstatus.empty()) {
      auto srv = oscsrv.load();
      if(srv) {
        auto msgargv = lo_message_get_argv(msg_status.msg);
        msgargv[0]->f = load;
        msgargv[1]->f = xruns;
        srv->dispatch_data_message(pathstatus.c_str(), msg_status.msg);
      }
    }
    if((load > warnload) || (load > criticalload)) {
      char ctmp[1024];
      ctmp[1023] = 0;
      if(load > criticalload) {
        snprintf(ctmp, 1023, "jack load is above %1.3g%% (%1.3g%%).",
                 criticalload, load);
        add_critical(ctmp);
        execute_critical_command();
      } else if(load > warnload) {
        snprintf(ctmp, 1023, "jack load is above %1.3g%% (%1.3g%%).", warnload,
                 load);
        add_warning(ctmp);
      }
      // DEBUG(load);
    }
    uint32_t llxruns(get_xruns());
    if(llxruns > lxruns) {
      uint32_t cnt(llxruns - lxruns);
      add_warning("xrun detected");
      lxruns = llxruns;
      auto t = std::chrono::steady_clock::now();
      std::chrono::duration<double> diff = t - t_prev;
      double delta_t = diff.count();
      if(delta_t > 0) {
        f_xrun *= c1;
        f_xrun += (1.0 - c1) * cnt / delta_t;
        if(f_xrun > maxxrunfreq) {
          char ctmp[1024];
          snprintf(ctmp, 1023,
                   "Average xrun frequency is above %1.3g Hz (%1.3g Hz)",
                   maxxrunfreq, f_xrun);
          add_critical(ctmp);
          execute_critical_command();
        }
      }
      t_prev = t;
    }
  }
}

int jackstatus_t::process(jack_nframes_t, const std::vector<float*>&,
                          const std::vector<float*>&)
{
  alive();
  return 0;
}

REGISTER_SENSORPLUGIN(jackstatus_t);

/*
 * Local Variables:
 * mode: c++
 * c-basic-offset: 2
 * indent-tabs-mode: nil
 * compile-command: "make -C .."
 * End:
 */
