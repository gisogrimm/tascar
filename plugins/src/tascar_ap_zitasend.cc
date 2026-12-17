/*
 * TASCAR audio plugin "zita_j2n": send multichannel audio over an IP
 * network in the zita-njbridge wire format.
 *
 * This is a port of the JACK client zita-j2n by Fons Adriaensen
 * (zita-njbridge, http://kokkinizita.linuxaudio.org) to a TASCAR audio
 * plugin. The network protocol is unchanged, so this plugin can send to
 * a standalone zita-n2j receiver, and a standalone zita-j2n sender can
 * feed the companion plugin "zita_n2j".
 *
 * The plugin transmits the audio it receives in ap_process() to the
 * configured destination address. A network thread (Nettx) performs the
 * actual send() calls; audio is handed over via a lock-free queue.
 *
 * Copyright (C) 2026
 * Licensed under the GNU General Public License, version 3 or later.
 *
 * Contains code from zita-njbridge, (C) 2011-2020 Fons Adriaensen,
 * GNU GPL v3 or later.
 */

#include "audioplugin.h"
#include "errorhandling.h"
#include "tascar_ap_zitanjbridge.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

class zita_j2n_t : public TASCAR::audioplugin_base_t {
public:
  zita_j2n_t(const TASCAR::audioplugin_cfg_t& cfg);
  ~zita_j2n_t();
  void configure() override;
  void release() override;
  void add_variables(TASCAR::osc_server_t* srv) override;
  void add_licenses(licensehandler_t* session) override;
  void ap_process(std::vector<TASCAR::wave_t>& chunk, const TASCAR::pos_t& pos,
                  const TASCAR::rotmat_t& o,
                  const TASCAR::transport_t& tp) override;

private:
  void cleanup();

  // Configuration (XML attributes).
  std::string addr;   // Destination address (unicast or multicast group).
  int32_t port = 0;       // Destination UDP port.
  std::string iface;  // Network interface for multicast.
  int32_t mtu = 1500;     // Maximum packet size.
  int32_t hops = 1;       // Multicast TTL.
  std::string form = "24bit";  // Sample format: 16bit, 24bit or float.
  bool ipv4 = false;
  bool ipv6 = false;
  int32_t chan = 0;  // Number of channels to send (0 = plugin channel count).
  int32_t prio = 40;  // Real-time priority of the network thread.

  // Runtime.
  zitanjb::Nettx nettx;
  zitanjb::Netdata descpack{40};
  zitanjb::Lfq_packdata* packq = nullptr;
  zitanjb::Lfq_timedata* timeq = nullptr;
  zitanjb::Sockaddr dest;
  zitanjb::sockfd_t sockfd = zitanjb::sock_invalid;
  int sform = zitanjb::Netdata::FM_24BIT;
  int psize = 0;
  int pper = 0;
  int npack = 0;
  int nchan_tx = 0;
  int bsize = 0;
  int fsamp = 0;
  std::vector<float> zeros;
  bool active = false;

  // Process callback state.
  int count = 0;
  int tscnt = 0;
  bool first = true;
  double t_next = 0;
  float overruns = 0;
};

zita_j2n_t::zita_j2n_t(const TASCAR::audioplugin_cfg_t& cfg)
    : audioplugin_base_t(cfg)
{
  GET_ATTRIBUTE(addr, "", "Destination IP address (unicast or multicast)");
  GET_ATTRIBUTE(port, "", "Destination UDP port");
  if(has_attribute("iface"))
    GET_ATTRIBUTE(iface, "", "Network interface name for multicast");
  if(has_attribute("mtu"))
    GET_ATTRIBUTE(mtu, "", "Maximum packet size in bytes");
  if(has_attribute("hops"))
    GET_ATTRIBUTE(hops, "", "Number of hops for multicast");
  if(has_attribute("form"))
    GET_ATTRIBUTE(form, "", "Sample format: 16bit, 24bit (default) or float");
  if(has_attribute("ipv4"))
    GET_ATTRIBUTE_BOOL(ipv4, "Use IPv4 only");
  if(has_attribute("ipv6"))
    GET_ATTRIBUTE_BOOL(ipv6, "Use IPv6 only");
  if(has_attribute("chan"))
    GET_ATTRIBUTE(chan, "",
                  "Number of channels to transmit (0 = plugin channels)");
  if(has_attribute("prio"))
    GET_ATTRIBUTE(prio, "", "Real-time priority of the network thread");
}

zita_j2n_t::~zita_j2n_t() { cleanup(); }

void zita_j2n_t::configure()
{
  TASCAR::audioplugin_base_t::configure();
  if(packq)
    cleanup();
  if(addr.empty())
    throw TASCAR::ErrMsg("zita_j2n: attribute \"addr\" is required.");
  if((port < 1) || (port > 65535))
    throw TASCAR::ErrMsg(
        "zita_j2n: attribute \"port\" (1..65535) is required.");
  if((chan < 0) || (chan > zitanjb::Netdata::MAXCHAN))
    throw TASCAR::ErrMsg(
        "zita_j2n: \"chan\" out of range (0..64, 0 = plugin channels).");
  if(ipv4 && ipv6)
    throw TASCAR::ErrMsg("zita_j2n: \"ipv4\" and \"ipv6\" are mutually "
                         "exclusive.");
  if(form == "16bit")
    sform = zitanjb::Netdata::FM_16BIT;
  else if(form == "24bit")
    sform = zitanjb::Netdata::FM_24BIT;
  else if(form == "float")
    sform = zitanjb::Netdata::FM_FLOAT;
  else
    throw TASCAR::ErrMsg(
        "zita_j2n: \"form\" must be one of \"16bit\", \"24bit\", \"float\".");
  int ipfam = AF_UNSPEC;
  if(ipv4)
    ipfam = AF_INET;
  if(ipv6)
    ipfam = AF_INET6;
  if(dest.set_addr(ipfam, SOCK_DGRAM, 0, addr.c_str()))
    throw TASCAR::ErrMsg("zita_j2n: address resolution failed for \"" + addr +
                         "\".");
  dest.set_port(port);
  bsize = (int)n_fragment;
  fsamp = (int)(f_sample + 0.5);
  if((bsize < 1) || (fsamp < 1))
    throw TASCAR::ErrMsg("zita_j2n: invalid audio configuration.");
  if(chan > 0)
    nchan_tx = std::min<int32_t>(chan, (int32_t)zitanjb::Netdata::MAXCHAN);
  else
    nchan_tx =
        (int)std::min<uint32_t>(n_channels, (uint32_t)zitanjb::Netdata::MAXCHAN);
  if(nchan_tx < 1)
    throw TASCAR::ErrMsg("zita_j2n: no channels to transmit.");
  bool mc = dest.is_multicast();
  if(mc) {
    if(iface.empty())
      throw TASCAR::ErrMsg(
          "zita_j2n: multicast requires the \"iface\" attribute.");
    sockfd = zitanjb::sock_open_mcsend(&dest, iface.c_str(), 1, hops);
  } else {
    if(!iface.empty())
      TASCAR::add_warning("zita_j2n: \"iface\" is ignored for unicast.");
    sockfd = zitanjb::sock_open_dgram(&dest, nullptr);
  }
  if(sockfd == zitanjb::sock_invalid)
    throw TASCAR::ErrMsg("zita_j2n: failed to open network socket.");
  psize = mtu - ((dest.family() == AF_INET6) ? 48 : 28);
  pper = zitanjb::Netdata::packetsperperiod(psize, bsize, sform, nchan_tx);
  if(pper < 1) {
    cleanup();
    throw TASCAR::ErrMsg("zita_j2n: MTU too small for the selected format "
                         "and channel count.");
  }
  npack = pper * (int)(ceil(0.25 * fsamp / bsize));
  packq = new zitanjb::Lfq_packdata(npack, psize);
  timeq = new zitanjb::Lfq_timedata(4);
  zeros.assign(bsize, 0.0f);
  descpack.init_audio_desc(0, sform, nchan_tx, psize, fsamp, bsize);
  count = 0;
  tscnt = 0;
  first = true;
  t_next = 0;
  if(nettx.start(packq, timeq, &descpack, sockfd, prio)) {
    cleanup();
    throw TASCAR::ErrMsg("zita_j2n: failed to start the network thread.");
  }
  active = true;
}

void zita_j2n_t::release()
{
  cleanup();
  TASCAR::audioplugin_base_t::release();
}

void zita_j2n_t::cleanup()
{
  active = false;
  if(packq) {
    nettx.stop();
    nettx.thr_join();
  }
  delete packq;
  packq = nullptr;
  delete timeq;
  timeq = nullptr;
  if(sockfd != zitanjb::sock_invalid) {
    zitanjb::sock_close(sockfd);
    sockfd = zitanjb::sock_invalid;
  }
}

void zita_j2n_t::add_variables(TASCAR::osc_server_t* srv)
{
  srv->set_variable_owner(
      TASCAR::strrep(TASCAR::tscbasename(__FILE__), ".cc", ""));
  srv->add_float("/overruns", &overruns);
  srv->unset_variable_owner();
}

void zita_j2n_t::add_licenses(licensehandler_t* session)
{
  audioplugin_base_t::add_licenses(session);
  session->add_license("GPL v3 or later",
                       "Fons Adriaensen <fons@linuxaudio.org>",
                       "zita-njbridge");
}

void zita_j2n_t::ap_process(std::vector<TASCAR::wave_t>& chunk,
                            const TASCAR::pos_t&, const TASCAR::rotmat_t&,
                            const TASCAR::transport_t&)
{
  if((!active) || (!packq))
    return;
  const uint32_t N = chunk.empty() ? n_fragment : chunk[0].n;
  if((int)N != bsize) {
    // Buffer size changed without reconfiguration: stop transmitting
    // until the host reconfigures the plugin.
    active = false;
    return;
  }

  // Cycle timing. This replaces jack_get_cycle_times() of the original
  // code: the monotonic clock is used to detect skipped cycles (xruns or
  // skipped periods) and to provide the transmit delay of the first
  // packet of each period.
  double t0 = zitanjb::tnow();
  double period = (double)bsize / fsamp;
  int nskip;
  if(first) {
    first = false;
    nskip = 0;
  } else {
    // Detect skipped cycles. The original code measures on the exact
    // period grid of jack_get_cycle_times(), where the interval between
    // consecutive cycles is an integer multiple of the period, so the
    // frame count only jumps by whole periods. The wall-clock interval
    // between process callbacks carries scheduling jitter, therefore it
    // is quantized to whole periods here: sub-period jitter does not
    // produce frame count jumps (the receiver would fill those with
    // silence, i.e. distortion), while skipped cycles are still
    // detected.
    int nper = (int)floor((t0 - t_next) / period + 0.5);
    if(nper < 1)
      nper = 1;
    nskip = (nper - 1) * bsize;
  }
  t_next = t0 + period;
  count += nskip;

  // Send periodic NTP timestamp (once per second).
  tscnt += bsize;
  if(tscnt >= fsamp) {
    tscnt -= fsamp;
    int dtime = (int)((zitanjb::tnow() - t0) * 1e6f);
    if(timeq->wr_avail() > 0) {
      zitanjb::Timedata* M = timeq->wr_datap();
      M->_count = count + bsize;
      zitanjb::tntp_now(&(M->_tsecs), &(M->_tfrac), -1e-6 * dtime);
      timeq->wr_commit();
    }
  }

  // Get channel data pointers. Channels beyond the plugin channel count
  // transmit silence, like unconnected JACK ports in the original tool.
  const float* inp[zitanjb::Netdata::MAXCHAN];
  for(int i = 0; i < nchan_tx; i++)
    inp[i] = ((uint32_t)i < chunk.size()) ? chunk[i].d : zeros.data();

  // Bresenham algorithm to divide the period into packets. The first
  // packet of a period has valid timing data.
  int bdiff = 0;
  int bstep = bsize / pper;
  int flags = zitanjb::Netdata::FL_TIMED;
  int dtime = (int)((zitanjb::tnow() - t0) * 1e6f);
  for(int j = 0; j < pper; j++) {
    int nfram = bstep;
    if(packq->wr_avail() > 0) {
      // Create and send an audio data packet.
      zitanjb::Netdata* D = packq->wr_datap();
      if(bdiff < 0)
        nfram++;  // Bresenham algorithm.
      D->init_audio_data(flags, sform, nchan_tx, count, nfram, dtime);
      for(int i = 0; i < nchan_tx; i++) {
        D->put_audio(i, 0, nfram, inp[i], 1);
        inp[i] += nfram;
      }
      packq->wr_commit();
      nettx.trigger();
      count += nfram;
      // Only used in the first packet of each period.
      dtime = 0;
      flags = 0;
    } else {
      // Transmit queue is full. Unlike the original tool, which
      // terminates, the plugin drops this period and continues; the
      // receiver will fill the gap with silence.
      overruns += 1;
      break;
    }
    // Update Bresenham algorithm.
    bdiff += nfram * pper - bsize;
  }
}

REGISTER_AUDIOPLUGIN(zita_j2n_t);

/*
 * Local Variables:
 * mode: c++
 * c-basic-offset: 2
 * indent-tabs-mode: nil
 * compile-command: "make -C .."
 * End:
 */
