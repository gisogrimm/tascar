/*
 * TASCAR audio plugin "zita_n2j": receive multichannel audio over an IP
 * network in the zita-njbridge wire format, with adaptive resampling.
 *
 * This is a port of the JACK client zita-n2j by Fons Adriaensen
 * (zita-njbridge, http://kokkinizita.linuxaudio.org) to a TASCAR audio
 * plugin. The network protocol is unchanged, so this plugin can receive
 * from a standalone zita-j2n sender, and a standalone zita-n2j receiver
 * can be fed by the companion plugin "zita_j2n".
 *
 * A network thread (Netrx) receives UDP packets, checks frame count
 * continuity (lost frames are replaced by silence) and tracks the
 * sender timing with a DLL. The audio callback runs a PLL-controlled
 * variable resampler (zita-resampler) which converts the sender stream
 * to the session sample rate and absorbs the network jitter. The
 * received audio replaces the content of the audio chunk, i.e. the
 * plugin should be placed where its output is the desired signal.
 *
 * The zita-resampler sources are compiled into this plugin, see the
 * README for the required file layout.
 *
 * Copyright (C) 2026
 * Licensed under the GNU General Public License, version 3 or later.
 *
 * Contains code from zita-njbridge, (C) 2011-2020 Fons Adriaensen, and
 * from zita-resampler, (C) 2006-2023 Fons Adriaensen, GNU GPL v3 or
 * later.
 */

// The zita-resampler implementation is compiled into this plugin.
#include "zita-resampler/resampler-table.cc"
#include "zita-resampler/resampler.cc"
#include "zita-resampler/vresampler.cc"
#include "zita-resampler/vresampler.h"

#include "audioplugin.h"
#include "errorhandling.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#include "tascar_ap_zitanjbridge.h"

class zita_n2j_t : public TASCAR::audioplugin_base_t {
public:
  zita_n2j_t(const TASCAR::audioplugin_cfg_t& cfg);
  ~zita_n2j_t();
  void configure() override;
  void release() override;
  void add_variables(TASCAR::osc_server_t* srv) override;
  void add_licenses(licensehandler_t* session) override;
  void ap_process(std::vector<TASCAR::wave_t>& chunk, const TASCAR::pos_t& pos,
                  const TASCAR::rotmat_t& o,
                  const TASCAR::transport_t& tp) override;

  // Set by the /resync OSC method, handled in the audio callback.
  std::atomic<bool> resync_req{false};

private:
  // Parse a channel list "1,3-5" into a 0-based, -1 terminated list.
  static int readlist(const char* s, int* list);
  void initwait(int nwait);
  void initsync();
  void setloop(double bw);
  void silence(std::vector<TASCAR::wave_t>& chunk, uint32_t N);
  void capture(std::vector<TASCAR::wave_t>& chunk, uint32_t N);
  void cleanup();

  // Configuration (XML attributes).
  std::string addr;         // Address to bind (multicast group, local address,
                            // or empty for any).
  int32_t port = 0;         // UDP port to listen on.
  std::string chan = "1,2"; // Channel list of the sender to receive.
  std::string iface;        // Network interface for multicast.
  double buff = 10;         // Additional buffering in milliseconds.
  int32_t filt = 0;         // Resampler filter delay (16..96, 0 = auto).
  bool ipv4 = false;
  bool ipv6 = false;
  int32_t prio = 40;             // Real-time priority of the network thread.
  int32_t tx_fsamp_max = 192000; // Highest expected sender rate (queue sizing).
  int32_t tx_fsize_max = 2048; // Largest expected sender period (queue sizing).

  // Runtime.
  zitanjb::Netrx netrx;
  zitanjb::Lfq_audio* audioq = nullptr;
  zitanjb::Lfq_int32* commq = nullptr;
  zitanjb::Lfq_timedata* timeq = nullptr;
  int chlist[zitanjb::Netdata::MAXCHAN + 1];
  int nchan_sel = 0;
  int nchan_use = 0;
  int bsize = 0;
  int fsamp = 0;
  int ppsec = 0;
  std::vector<float> ibuff; // Interleaved resampler output buffer.

  // Session parameters (mirrored from the netrx thread atomics).
  uint32_t session_seen = 0;
  double ratio = 1.0;
  double cur_ratio = 0.0;
  int filt_eff = 16;
  bool have_resamp = false;

  // Process callback state, ported from Jackrx.
  enum { INIT, IDLE, WAIT, SYNC0, SYNC1, SYNC2, PROC1, PROC2, TXEND, FATAL };
  int state = INIT;
  int count = 0;
  int limit = 0;
  bool first = true;
  double t_next = 0;
  double t_a0 = 0;
  double t_a1 = 0;
  double t_j0 = 0;
  int k_a0 = 0;
  int k_a1 = 0;
  double delay = 0;
  double w0 = 0;
  double w1 = 0;
  double w2 = 0;
  double z1 = 0;
  double z2 = 0;
  double z3 = 0;
  double rcorr = 1.0;
  VResampler resamp;

  // OSC readouts, written by the audio callback.
  float osc_err_ms = 0;
  float osc_ratio = 1;
};

int zita_n2j_t::readlist(const char* s, int* list)
{
  // Parse channel list. This must be a string consisting of decimal
  // integers in strictly ascending order and separated by ',' or '-',
  // the latter denoting a range. Ported from zita-n2j.
  int c, i, j, k, n;

  i = 0;
  k = 0;
  c = ',';
  while(c) {
    if(sscanf(s, "%d%n", &j, &n) != 1)
      return 0;
    if((j <= i) || (j > zitanjb::Netdata::MAXCHAN))
      return 0;
    if(c == ',')
      list[k++] = j - 1;
    else if(c == '-')
      while(++i <= j)
        list[k++] = i - 1;
    else
      return 0;
    i = j;
    s += n;
    do
      c = *s++;
    while(c && isblank(c));
  }
  list[k] = -1;
  return k;
}

zita_n2j_t::zita_n2j_t(const TASCAR::audioplugin_cfg_t& cfg)
    : audioplugin_base_t(cfg)
{
  GET_ATTRIBUTE(addr, "", "IP address to bind (empty: any)");
  GET_ATTRIBUTE(port, "", "UDP port to listen on");
  if(has_attribute("chan"))
    GET_ATTRIBUTE(chan, "", "Channel list, e.g. \"1,2\" or \"1-4\"");
  if(has_attribute("iface"))
    GET_ATTRIBUTE(iface, "", "Network interface name for multicast");
  if(has_attribute("buff"))
    GET_ATTRIBUTE(buff, "", "Additional buffering in milliseconds");
  if(has_attribute("filt"))
    GET_ATTRIBUTE(filt, "", "Resampler filter delay (16..96, 0 = auto)");
  if(has_attribute("ipv4"))
    GET_ATTRIBUTE_BOOL(ipv4, "Use IPv4 only");
  if(has_attribute("ipv6"))
    GET_ATTRIBUTE_BOOL(ipv6, "Use IPv6 only");
  if(has_attribute("prio"))
    GET_ATTRIBUTE(prio, "", "Real-time priority of the network thread");
  if(has_attribute("tx_fsamp_max"))
    GET_ATTRIBUTE(tx_fsamp_max, "",
                  "Highest expected sender sample rate (queue sizing)");
  if(has_attribute("tx_fsize_max"))
    GET_ATTRIBUTE(tx_fsize_max, "",
                  "Largest expected sender period size (queue sizing)");
}

zita_n2j_t::~zita_n2j_t()
{
  cleanup();
}

void zita_n2j_t::configure()
{
  TASCAR::audioplugin_base_t::configure();
  if(audioq)
    cleanup();
  nchan_sel = readlist(chan.c_str(), chlist);
  if(nchan_sel < 1)
    throw TASCAR::ErrMsg("zita_n2j: format error in \"chan\" list.");
  if((port < 1) || (port > 65535))
    throw TASCAR::ErrMsg(
        "zita_n2j: attribute \"port\" (1..65535) is required.");
  if((buff < 0) || (buff > 4000))
    throw TASCAR::ErrMsg("zita_n2j: \"buff\" out of range (0..4000 ms).");
  if(filt && ((filt < 16) || (filt > 96)))
    throw TASCAR::ErrMsg(
        "zita_n2j: \"filt\" out of range (16..96, or 0 for auto).");
  if(ipv4 && ipv6)
    throw TASCAR::ErrMsg("zita_n2j: \"ipv4\" and \"ipv6\" are mutually "
                         "exclusive.");
  bsize = (int)n_fragment;
  fsamp = (int)(f_sample + 0.5);
  if((bsize < 1) || (fsamp < 1))
    throw TASCAR::ErrMsg("zita_n2j: invalid audio configuration.");
  nchan_use = std::min<uint32_t>((uint32_t)nchan_sel, n_channels);
  if(nchan_use < 1)
    throw TASCAR::ErrMsg("zita_n2j: no channels to receive.");
  if((uint32_t)nchan_sel != n_channels)
    TASCAR::add_warning("zita_n2j: number of selected channels (" +
                        std::to_string(nchan_sel) +
                        ") differs from the plugin channel count (" +
                        std::to_string(n_channels) + ").");
  // Audio queue. The actual sender parameters are only known when the
  // descriptor packet arrives, so the queue is sized for the worst case
  // configured via tx_fsamp_max and tx_fsize_max:
  //   k_buf = tx_fsize + (rx period + buffering) * tx_fsamp
  double t_rx = (double)bsize / fsamp;
  double t_del = 1e-3 * buff;
  int k_buf = tx_fsize_max + (int)((t_rx + t_del) * tx_fsamp_max + 0.5);
  int k;
  for(k = 256; k < 2 * k_buf; k *= 2)
    ;
  audioq = new zitanjb::Lfq_audio(k, nchan_use);
  commq = new zitanjb::Lfq_int32(16);
  timeq = new zitanjb::Lfq_timedata(256);
  ibuff.assign((size_t)bsize * nchan_use, 0.0f);
  // Receiver address.
  zitanjb::Sockaddr Arx;
  if(Arx.set_addr(ipv4 ? AF_INET : (ipv6 ? AF_INET6 : AF_UNSPEC), SOCK_DGRAM, 0,
                  addr.empty() ? nullptr : addr.c_str()))
    throw TASCAR::ErrMsg("zita_n2j: address resolution failed for \"" + addr +
                         "\".");
  Arx.set_port(port);
  netrx.set_addr(Arx, iface.c_str());
  if(netrx.open_socket() == zitanjb::sock_invalid)
    throw TASCAR::ErrMsg("zita_n2j: failed to open network socket.");
  if(netrx.start(audioq, commq, timeq, chlist, prio)) {
    cleanup();
    throw TASCAR::ErrMsg("zita_n2j: failed to start the network thread.");
  }
  ppsec = (fsamp + bsize / 2) / bsize;
  state = INIT;
  first = true;
  t_next = 0;
  rcorr = 1.0;
  session_seen = 0;
  initwait(ppsec / 2);
}

void zita_n2j_t::release()
{
  cleanup();
  TASCAR::audioplugin_base_t::release();
}

void zita_n2j_t::cleanup()
{
  netrx.stop();
  netrx.thr_join();
  delete audioq;
  audioq = nullptr;
  delete commq;
  commq = nullptr;
  delete timeq;
  timeq = nullptr;
  state = INIT;
}

void zita_n2j_t::initwait(int nwait)
{
  // Enter the WAIT state; synchronisation starts nwait periods later.
  count = -nwait;
  state = WAIT;
}

void zita_n2j_t::initsync()
{
  // Reset all lock-free queues.
  commq->reset();
  timeq->reset();
  audioq->reset();
  // Resampler ratio and filter delay for this session.
  int tx_fs = netrx.tx_fsamp.load();
  ratio = (double)fsamp / tx_fs;
  if(filt > 0) {
    filt_eff = filt;
  } else {
    int k = (fsamp < tx_fs) ? fsamp : tx_fs;
    if(k < 44100)
      k = 44100;
    filt_eff = (int)((6.7 * k) / (k - 38000));
    if(filt_eff < 16)
      filt_eff = 16;
  }
  // Set up the resampler. This allocates memory and therefore happens
  // only when the ratio changes, i.e. once per reconnection with a
  // different sender rate, while the plugin outputs silence anyway.
  if((!have_resamp) || (ratio != cur_ratio)) {
    resamp.setup(ratio, (unsigned int)nchan_use, (unsigned int)filt_eff);
    resamp.set_rrfilt(100);
    have_resamp = true;
  }
  cur_ratio = ratio;
  // Reset and prefill the resampler.
  resamp.reset();
  resamp.inp_count = resamp.inpsize() / 2 - 1;
  resamp.out_count = 10000;
  resamp.process();
  // Initialise state variables.
  first = true;
  t_a0 = t_a1 = 0;
  k_a0 = k_a1 = 0;
  // Initialise loop filter state.
  z1 = z2 = z3 = 0;
  // Target delay in transmitted frames.
  delay = 1e-3 * buff * tx_fs;
  limit = (int)(fsamp / ratio);
  // Activate the netrx thread.
  commq->wr_int32(zitanjb::Netrx::PROC);
  state = SYNC0;
}

void zita_n2j_t::setloop(double bw)
{
  // Set the loop bandwidth to bw Hz.
  double w = 6.28 * bw * bsize / fsamp;
  w0 = 1.0 - exp(-20.0 * w);
  w1 = w * 2.0 * ratio / bsize;
  w2 = w / 2.0;
}

void zita_n2j_t::silence(std::vector<TASCAR::wave_t>& chunk, uint32_t N)
{
  for(auto& c : chunk)
    memset(c.d, 0, N * sizeof(float));
}

void zita_n2j_t::capture(std::vector<TASCAR::wave_t>& chunk, uint32_t N)
{
  // Read from the audio queue and resample. The while loop takes care
  // of wraparound. The queue is allowed to underrun, zero valued
  // samples are used in that case (VResampler generates zeros when
  // inp_data is null).
  resamp.out_count = N;
  resamp.out_data = ibuff.data();
  while(resamp.out_count) {
    int k1 = audioq->rd_avail();
    int k2 = audioq->rd_linav();
    if(k1 > 0) {
      resamp.inp_count = (k1 < k2) ? k1 : k2;
      resamp.inp_data = audioq->rd_datap();
    } else {
      resamp.inp_count = 999999;
      resamp.inp_data = nullptr;
    }
    // Resample up to a full output buffer.
    k1 = resamp.inp_count;
    resamp.process();
    k1 -= resamp.inp_count;
    // Adjust the audio queue state by the number of frames consumed.
    audioq->rd_commit(k1);
  }
  // Deinterleave into the chunk channels.
  int nch_out = std::min<uint32_t>((uint32_t)nchan_use, chunk.size());
  for(int j = 0; j < nch_out; j++) {
    float* q = chunk[j].d;
    for(uint32_t i = 0; i < N; i++)
      q[i] = ibuff[(size_t)i * nchan_use + j];
  }
  for(uint32_t j = (uint32_t)nch_out; j < chunk.size(); j++)
    memset(chunk[j].d, 0, N * sizeof(float));
}

int osc_resync(const char*, const char*, lo_arg**, int, lo_message,
               void* user_data)
{
  zita_n2j_t* h((zita_n2j_t*)user_data);
  if(h) {
    h->resync_req = true;
    return 0;
  }
  return 1;
}

void zita_n2j_t::add_variables(TASCAR::osc_server_t* srv)
{
  srv->set_variable_owner(
      TASCAR::strrep(TASCAR::tscbasename(__FILE__), ".cc", ""));
  srv->add_float("/err_ms", &osc_err_ms);
  srv->add_float("/ratio", &osc_ratio);
  srv->add_method("/resync", "", osc_resync, this);
  srv->unset_variable_owner();
}

void zita_n2j_t::add_licenses(licensehandler_t* session)
{
  audioplugin_base_t::add_licenses(session);
  session->add_license("GPL v3 or later",
                       "Fons Adriaensen <fons@linuxaudio.org>",
                       "zita-njbridge");
  session->add_license("GPL v3 or later",
                       "Fons Adriaensen <fons@linuxaudio.org>",
                       "zita-resampler");
}

void zita_n2j_t::ap_process(std::vector<TASCAR::wave_t>& chunk,
                            const TASCAR::pos_t&, const TASCAR::rotmat_t&,
                            const TASCAR::transport_t&)
{
  if((!audioq) || (!commq) || (!timeq))
    return;
  const uint32_t N = chunk.empty() ? n_fragment : chunk[0].n;
  if((int)N != bsize) {
    // Buffer size changed without reconfiguration: output silence until
    // the host reconfigures the plugin.
    silence(chunk, N);
    return;
  }

  // OSC resync request.
  if(resync_req.exchange(false))
    initwait(ppsec / 2);

  // Terminal states: the netrx thread has ended the session and waits
  // for a new descriptor packet. Re-arm the wait state.
  if(state >= TXEND) {
    initwait(ppsec / 2);
    session_seen = netrx.session_id.load();
  }

  // Output silence if idle.
  if(state < WAIT) {
    silence(chunk, N);
    return;
  }

  if(state == WAIT) {
    silence(chunk, N);
    // Wait for session parameters from the netrx thread. A new session
    // restarts the pre-synchronisation delay. Synchronisation only
    // starts while a session is actually active (audio packets are
    // being received), so no sync attempt is made against stale
    // parameters after the sender terminated.
    uint32_t sid = netrx.session_id.load();
    if(sid != session_seen) {
      session_seen = sid;
      count = -(ppsec / 2);
    }
    if((netrx.tx_fsamp.load() <= 0) || (!netrx.session_active.load()))
      return;
    // Start synchronisation 1/2 second after entering the WAIT state.
    if(++count == 0)
      initsync();
    else
      return;
  }

  // Local timing. This replaces jack_get_cycle_times() of the original
  // code: the monotonic clock is used to detect skipped cycles and to
  // correlate the local receive time with the network arrival times
  // (both threads use the same clock domain).
  double t0 = zitanjb::tnow();
  t_j0 = t0;
  double period = (double)bsize / fsamp;
  int nskip;
  if(first) {
    first = false;
    nskip = 0;
  } else {
    // Detect skipped cycles, quantized to whole periods (see the sender
    // plugin for the rationale): sub-period scheduling jitter of the
    // wall-clock interval must not skip frames in the audio queue.
    int nper = (int)floor((t0 - t_next) / period + 0.5);
    if(nper < 1)
      nper = 1;
    nskip = (int)((nper - 1) * bsize / ratio);
  }
  t_next = t0 + period;
  audioq->rd_commit(nskip);

  // Check if we have info from the netrx thread. If the queue is full
  // restart synchronisation. This can happen e.g. on an engine timeout,
  // or when too many cycles have been skipped.
  if(timeq->rd_avail() >= timeq->nelm()) {
    initwait(ppsec / 2);
    return;
  }
  bool shift = true;
  while(timeq->rd_avail()) {
    zitanjb::Timedata* D = timeq->rd_datap();
    switch(D->_flags) {
    case zitanjb::Netrx::WAIT:
      // Restart synchronisation in case the netrx thread signals a
      // problem. This will happen when the sender goes into
      // freewheeling mode or is suspended.
      initwait(ppsec / 2);
      return;
    case zitanjb::Netrx::PROC:
      // Frame count and reception time stamp.
      if(shift) {
        shift = false;
        t_a0 = t_a1;
        k_a0 = k_a1;
        if(state < SYNC2)
          state++;
      }
      k_a1 = D->_count;
      t_a1 = D->_tjack;
      break;
    case zitanjb::Netrx::TERM:
      // Sender terminated.
      state = TXEND;
      return;
    case zitanjb::Netrx::FAIL:
      // Fatal error in netrx thread.
      state = FATAL;
      return;
    }
    timeq->rd_commit();
  }

  double err = 0;
  if(state >= SYNC2) {
    // Compute the delay error.
    double d1 = zitanjb::tdiff(t_j0, t_a0);
    double d2 = zitanjb::tdiff(t_a1, t_a0);
    // This must be done as integer as both terms will overflow.
    int k = k_a0 - audioq->nrd();
    err = k + (k_a1 - k_a0) * d1 / d2 + resamp.inpdist() - delay;
    if(state == SYNC2) {
      // We have the first delay error value. Adjust the audio queue to
      // obtain the actually wanted delay, and start tracking.
      k = (int)floor(err + 0.5);
      audioq->rd_commit(k);
      err -= k;
      setloop(0.5);
      state = PROC1;
    }
  }

  // Switch to lower bandwidth after 4 seconds.
  if((state == PROC1) && (++count == 4 * ppsec)) {
    state = PROC2;
    setloop(0.05);
  }

  if(state >= PROC1) {
    // Run loop filter and set the resample ratio.
    z1 += w0 * (w1 * err - z1);
    z2 += w0 * (z1 - z2);
    z3 += w2 * z2;
    if(fabs(z3) > 0.05) {
      // Something is really wrong. Wait 10 seconds, then restart.
      initwait(10 * ppsec);
      return;
    }
    rcorr = 1 - (z2 + z3);
    if(rcorr > 1.05)
      rcorr = 1.05;
    if(rcorr < 0.95)
      rcorr = 0.95;
    resamp.set_rratio(rcorr);
    // Resample and transfer between the audio queue and the chunk.
    capture(chunk, N);
    int k = audioq->rd_avail();
    int tx_fs = netrx.tx_fsamp.load();
    osc_err_ms = (tx_fs > 0) ? (float)(1000.0 * err / tx_fs) : 0.0f;
    osc_ratio = (float)rcorr;
    if(k < -limit)
      state = TXEND;
  } else {
    silence(chunk, N);
  }
}

REGISTER_AUDIOPLUGIN(zita_n2j_t);

/*
 * Local Variables:
 * mode: c++
 * c-basic-offset: 2
 * indent-tabs-mode: nil
 * compile-command: "make -C .."
 * End:
 */
