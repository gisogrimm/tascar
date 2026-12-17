/**
 * @file   tascar_ap_zitanjbridge.h
 *
 * @brief  Infrastructure for the TASCAR audio plugins "zita_j2n" (sender)
 *         and "zita_n2j" (receiver), ported from zita-njbridge.
 *
 * This file contains the parts of zita-njbridge which are shared by the
 * sender and receiver plugin: the network packet format (Netdata), the
 * lock-free queues, a semaphore with timed wait, a thread class, UDP
 * socket helpers (unicast, multicast, IPv4/IPv6), and the network
 * transmit/receive threads.
 *
 * Differences with respect to the original zita-njbridge code:
 * - There is no JACK client here. The plugins run inside the TASCAR
 *   process callback; audio is exchanged with the network threads only
 *   via the lock-free queues.
 * - jack_get_cycle_times()/jack_get_time() are replaced by a monotonic
 *   clock (std::chrono::steady_clock). Network threads and audio
 *   callback share the same clock domain.
 * - The receiver thread handles reconnection internally: after the
 *   sender terminates (or a socket error occurs) it waits for a new
 *   audio descriptor packet and publishes the new session parameters
 *   via atomics.
 * - The transmit thread sends periodic keep-alive descriptor packets
 *   using a semaphore with timeout.
 * - Runs on Linux, macOS, and Windows (MSYS2/MinGW toolchain). On
 *   Windows the Winsock2 API is used, and the requested POSIX
 *   real-time scheduling is replaced by a best-effort thread priority.
 *
 * The network protocol is unchanged, so the plugins are wire-compatible
 * with the standalone zita-j2n and zita-n2j tools.
 *
 * Original code: (C) 2011-2020 Fons Adriaensen, GNU GPL v3 or later.
 * TASCAR port:   (C) 2026, GNU GPL v3 or later.
 */
#ifndef TASCAR_AP_ZITANJBRIDGE_H
#define TASCAR_AP_ZITANJBRIDGE_H

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#ifdef _WIN32
// Winsock2 must be included before windows.h (same requirement as in
// libtascar). If the build system does not define the Windows feature
// level, request Windows 8, so that GetSystemTimePreciseAsFileTime()
// and the IP helper API are declared.
#ifdef _WINDOWS_
#define ZITANJB_WINDOWS_H_PREINCLUDED
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0602
#define ZITANJB_WINNT_FALLBACK
#endif
#ifndef WINVER
#define WINVER 0x0602
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
// <sched.h> may not be present; only the policy values are needed.
#ifndef SCHED_FIFO
#define SCHED_FIFO 1
#endif
#ifndef SCHED_RR
#define SCHED_RR 2
#endif
#else
#include <arpa/inet.h>
#include <errno.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <semaphore.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>
#endif
#include <pthread.h>
#include <time.h>

// The float sample format stores samples in network byte order. Like the
// original code running on little-endian hosts, the conversion below
// assumes a little-endian CPU.
#if defined(__BYTE_ORDER__) && (__BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__)
#error "tascar_ap_zitanjbridge.h assumes a little-endian host."
#endif

namespace zitanjb {

#ifdef _WIN32
  /** Socket handle type (SOCKET on Windows, file descriptor elsewhere). */
  typedef SOCKET sockfd_t;
  /** Value of an invalid socket handle. */
  constexpr sockfd_t sock_invalid = INVALID_SOCKET;
#else
  typedef int sockfd_t;
  constexpr sockfd_t sock_invalid = -1;
#endif

#ifdef _WIN32
  // Initialize Winsock once per plugin library. WSAStartup() is
  // reference-counted, so this coexists with the initialization done
  // by libtascar or liblo.
  struct winsock_init_t {
    winsock_init_t()
    {
      WSADATA wsa;
      WSAStartup(MAKEWORD(2, 2), &wsa);
    }
    ~winsock_init_t() { WSACleanup(); }
  };
  inline winsock_init_t winsock_init_instance;
#endif

  /** Monotonic wall-clock time in seconds (replaces jack_get_time()). */
  inline double tnow()
  {
    return std::chrono::duration_cast<std::chrono::duration<double>>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
  }

  /** Difference of two timestamps (replaces tjack_diff(); no wrapping is
   *  needed since both values come from the same monotonic clock). */
  inline double tdiff(double a, double b) { return a - b; }

  /** NTP timestamp, from zita-njbridge timers.h. */
  inline void tntp_now(uint32_t* secs, uint32_t* frac, double dt = 0.0)
  {
#ifdef _WIN32
    // Replaces gettimeofday(): system time in 100 ns units since
    // 1601-01-01, converted to Unix epoch seconds. The precise variant
    // is only used if it is known to be declared (it needs the
    // Windows 8 feature level at the time windows.h was included).
    FILETIME ft;
#if defined(ZITANJB_WINDOWS_H_PREINCLUDED) && defined(ZITANJB_WINNT_FALLBACK)
    GetSystemTimeAsFileTime(&ft);
#elif defined(_WIN32_WINNT) && (_WIN32_WINNT < 0x0602)
    GetSystemTimeAsFileTime(&ft);
#else
    GetSystemTimePreciseAsFileTime(&ft);
#endif
    uint64_t t = (((uint64_t)ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
    // Seconds and fraction of a second since the Unix epoch (1970).
    int64_t secs1970 = (int64_t)(t / 10000000ULL) - 11644473600LL;
    double f = 1e-7 * (double)(t % 10000000ULL) + dt;
    int32_t s = (int32_t)floor(f);
    *frac = (uint32_t)ldexp(f - s, 32);
    *secs = (uint32_t)((uint64_t)secs1970 + 0x83AA7E80 + (uint64_t)(int64_t)s);
#else
    struct timeval T;
    gettimeofday(&T, 0);
    double f = 1e-6 * T.tv_usec + dt;
    int32_t s = (int32_t)floor(f);
    *frac = (uint32_t)ldexp(f - s, 32);
    *secs = T.tv_sec + 0x83AA7E80 + s;
#endif
  }

  inline void msleep(int ms)
  {
#ifdef _WIN32
    Sleep(ms);
#else
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, nullptr);
#endif
  }

  /**
     \brief Network packet format, ported verbatim from zita-njbridge
     netdata.h/netdata.cc.

     All multi-byte fields use network byte order. The magic header is
     "znjb".
   */
  class Netdata {
  public:
    Netdata(int size) : _size(size), _dlen(0), _data(new uint8_t[size]) {}
    ~Netdata() { delete[] _data; }
    Netdata(const Netdata&) = delete;
    Netdata& operator=(const Netdata&) = delete;

    enum { MAXCHAN = 64 };
    enum { FM_16BIT, FM_24BIT, FM_FLOAT };
    enum { TY_ADESC, TY_ADATA };
    enum {
      FL_TIMED = 0x01,  // Valid dtime field, start of period.
      FL_SUSP = 0x02,   // Transmission is suspended.
      FL_SKIP = 0x04,   // Token packet for skipped frames.
      FL_TERM = 0x80    // Sender terminates.
    };

    uint8_t* data() const { return _data; }
    int size() const { return _size; }  // Allocated size, normally MTU.
    int dlen() const { return _dlen; }  // Used size in bytes.

    void init_audio_desc(int flags, int sform, int nchan, int psmax, int fsamp,
                         int fsize);
    void init_audio_data(int flags, int sform, int nchan, int count, int nfram,
                         int dtime);
    void set_flags(int flags) { _data[FLAGS] = flags; }
    void set_tmark(int32_t tfcnt, uint32_t tsecs, uint32_t tfrac);

    int check_ptype() const;
    int get_ptype() const { return _data[PTYPE]; }
    int get_flags() const { return _data[FLAGS]; }
    int get_sform() const { return _data[SFORM]; }
    int get_nchan() const { return _data[NCHAN]; }
    int get_psmax() const { return getint(PSMAX); }
    int get_fsamp() const { return getint(FSAMP); }
    int get_fsize() const { return getint(FSIZE); }
    int get_tfcnt() const { return getint(TFCNT); }
    int get_tsecs() const { return getint(TSECS); }
    int get_tfrac() const { return getint(TFRAC); }
    int get_count() const { return getint(COUNT); }
    int get_nfram() const { return getint(NFRAM); }
    int get_dtime() const { return getint(DTIME); }

    void put_audio(int chan, int offs, int nsamp, const float* adata,
                   int astep);
    void put_zeros(int chan, int offs, int nsamp);
    void get_audio(int chan, int offs, int nsamp, float* adata, int astep) const;

    static int packetsperperiod(int maxsize, int period, int sform, int nchan);

  private:
    // Byte offsets.
    enum {
      // All packets
      PTYPE = 4,
      FLAGS = 5,
      // All audio packets
      SFORM = 6,
      NCHAN = 7,
      // Descriptor packet
      PSMAX = 8,
      FSAMP = 12,
      FSIZE = 16,
      TFCNT = 20,
      TSECS = 24,
      TFRAC = 28,
      DPEND = 32,
      // Sample data packet
      COUNT = 8,
      NFRAM = 12,
      DTIME = 16,
      ADATA = 20
    };

    void init_header(int ptype, int flags, int sform, int nchan);

    void putint(int k, int32_t v)
    {
      _data[k++] = v >> 24;
      _data[k++] = v >> 16;
      _data[k++] = v >> 8;
      _data[k] = v;
    }
    int32_t getint(int k) const
    {
      int32_t v;
      v = _data[k++] << 24;
      v += _data[k++] << 16;
      v += _data[k++] << 8;
      v += _data[k];
      return v;
    }

    int _size;
    int _dlen;
    uint8_t* _data;
  };

  inline void Netdata::init_header(int ptype, int flags, int sform, int nchan)
  {
    _data[0] = 'z';
    _data[1] = 'n';
    _data[2] = 'j';
    _data[3] = 'b';
    _data[PTYPE] = ptype;
    _data[FLAGS] = flags;
    _data[SFORM] = sform;
    _data[NCHAN] = nchan;
  }

  inline void Netdata::init_audio_desc(int flags, int sform, int nchan,
                                       int psmax, int fsamp, int fsize)
  {
    init_header(TY_ADESC, flags, sform, nchan);
    putint(PSMAX, psmax);
    putint(FSAMP, fsamp);
    putint(FSIZE, fsize);
    putint(TFCNT, 0);
    putint(TSECS, 0);
    putint(TFRAC, 0);
    _dlen = DPEND;
  }

  inline void Netdata::init_audio_data(int flags, int sform, int nchan,
                                       int count, int nfram, int dtime)
  {
    int b;
    switch(sform) {
    case FM_16BIT: b = 2; break;
    case FM_24BIT: b = 3; break;
    case FM_FLOAT: b = 4; break;
    default: b = 0;
    }
    init_header(TY_ADATA, flags, sform, nchan);
    putint(COUNT, count);
    putint(NFRAM, nfram);
    putint(DTIME, dtime);
    _dlen = ADATA + b * nchan * nfram;
  }

  inline void Netdata::set_tmark(int32_t tfcnt, uint32_t tsecs, uint32_t tfrac)
  {
    putint(TFCNT, tfcnt);
    putint(TSECS, tsecs);
    putint(TFRAC, tfrac);
  }

  inline int Netdata::check_ptype() const
  {
    if((_data[0] != 'z') || (_data[1] != 'n') || (_data[2] != 'j') ||
       (_data[3] != 'b'))
      return -1;
    return _data[PTYPE];
  }

  inline int Netdata::packetsperperiod(int maxsize, int period, int sform,
                                       int nchan)
  {
    int b, n;
    switch(sform) {
    case FM_16BIT: b = 2; break;
    case FM_24BIT: b = 3; break;
    case FM_FLOAT: b = 4; break;
    default: return -1;
    }
    n = (maxsize - ADATA) / (b * nchan);  // Number of frames per packet.
    return (period + n - 1) / n;          // Number of packets per period.
  }

#define ZITANJB_R16 32767
#define ZITANJB_R24 8388607

  inline void Netdata::put_audio(int chan, int offs, int nsamp,
                                 const float* adata, int astep)
  {
    int i, v, nch, fmt;
    uint8_t *q, *p;

    nch = _data[NCHAN];
    fmt = _data[SFORM];
    switch(fmt) {
    case FM_16BIT:
      q = _data + ADATA + 2 * (nch * offs + chan);
      for(i = 0; i < nsamp; i++) {
        v = (int)(ZITANJB_R16 * adata[i * astep] + 0.5f);
        if(v > ZITANJB_R16) v = ZITANJB_R16;
        if(v < -ZITANJB_R16) v = -ZITANJB_R16;
        q[0] = v >> 8;
        q[1] = v;
        q += 2 * nch;
      }
      break;
    case FM_24BIT:
      q = _data + ADATA + 3 * (nch * offs + chan);
      for(i = 0; i < nsamp; i++) {
        v = (int)(ZITANJB_R24 * adata[i * astep] + 0.5f);
        if(v > ZITANJB_R24) v = ZITANJB_R24;
        if(v < -ZITANJB_R24) v = -ZITANJB_R24;
        q[0] = v >> 16;
        q[1] = v >> 8;
        q[2] = v;
        q += 3 * nch;
      }
      break;
    case FM_FLOAT:
      // Host (little-endian) to network byte order.
      p = (uint8_t*)adata;
      q = _data + ADATA + 4 * (nch * offs + chan);
      for(i = 0; i < nsamp; i++) {
        q[0] = p[3];
        q[1] = p[2];
        q[2] = p[1];
        q[3] = p[0];
        p += 4 * astep;
        q += 4 * nch;
      }
      break;
    }
  }

  inline void Netdata::put_zeros(int chan, int offs, int nsamp)
  {
    int nch = _data[NCHAN];
    int fmt = _data[SFORM];
    int b = (fmt == FM_16BIT) ? 2 : (fmt == FM_24BIT) ? 3 : 4;
    uint8_t* q = _data + ADATA + b * (nch * offs + chan);
    for(int i = 0; i < nsamp; i++) {
      memset(q, 0, b);
      q += b * nch;
    }
  }

  inline void Netdata::get_audio(int chan, int offs, int nsamp, float* adata,
                                 int astep) const
  {
    int i, v, nch, fmt;
    uint8_t *p, *q;

    nch = _data[NCHAN];
    fmt = _data[SFORM];
    switch(fmt) {
    case FM_16BIT:
      p = _data + ADATA + 2 * (nch * offs + chan);
      for(i = 0; i < nsamp; i++) {
        v = p[0];
        if(v & 128) v -= 256;
        adata[i * astep] = (float)((v << 8) + p[1]) / ZITANJB_R16;
        p += 2 * nch;
      }
      break;
    case FM_24BIT:
      p = _data + ADATA + 3 * (nch * offs + chan);
      for(i = 0; i < nsamp; i++) {
        v = p[0];
        if(v & 128) v -= 256;
        adata[i * astep] = (float)((v << 16) + (p[1] << 8) + p[2]) / ZITANJB_R24;
        p += 3 * nch;
      }
      break;
    case FM_FLOAT:
      // Network to host (little-endian) byte order.
      p = _data + ADATA + 4 * (nch * offs + chan);
      q = (uint8_t*)adata;
      for(i = 0; i < nsamp; i++) {
        q[0] = p[3];
        q[1] = p[2];
        q[2] = p[1];
        q[3] = p[0];
        p += 4 * nch;
        q += 4 * astep;
      }
      break;
    }
  }

#undef ZITANJB_R16
#undef ZITANJB_R24

  /**
     \brief Lock-free queues, ported verbatim from zita-njbridge
     lfqueue.h/lfqueue.cc.
   */
  class Timedata {
  public:
    int32_t _flags;
    int32_t _count;  // Frame count
    double _tjack;   // Receive time [s], monotonic clock
    uint32_t _tsecs;  // Seconds of NTP time
    uint32_t _tfrac;  // Fraction of NTP time
  };

  // Queue of timing info. Single element read/write.
  // Nelm will be rounded up to a power of 2.
  class Lfq_timedata {
  public:
    Lfq_timedata(int nelm) : _nwr(0), _nrd(0)
    {
      int k;
      for(k = 1; k < nelm; k <<= 1)
        ;
      _nelm = k;
      _mask = k - 1;
      _data = new Timedata[k];
    }
    ~Lfq_timedata() { delete[] _data; }
    void reset() { _nwr = _nrd = 0; }
    int nelm() const { return _nelm; }
    int wr_avail() const { return _nelm - _nwr + _nrd; }
    Timedata* wr_datap() { return _data + (_nwr & _mask); }
    void wr_commit() { _nwr++; }
    int rd_avail() const { return _nwr - _nrd; }
    Timedata* rd_datap() { return _data + (_nrd & _mask); }
    void rd_commit() { _nrd++; }

  private:
    Timedata* _data;
    int _nelm;
    int _mask;
    int _nwr;
    int _nrd;
  };

  // Queue of 32-bit elements. Single element read/write.
  class Lfq_int32 {
  public:
    Lfq_int32(int nelm) : _nwr(0), _nrd(0)
    {
      int k;
      for(k = 1; k < nelm; k <<= 1)
        ;
      _nelm = k;
      _mask = k - 1;
      _data = new int32_t[k];
    }
    ~Lfq_int32() { delete[] _data; }
    int nelm() const { return _nelm; }
    void reset() { _nwr = _nrd = 0; }
    int wr_avail() const { return _nelm - _nwr + _nrd; }
    void wr_commit() { _nwr++; }
    int rd_avail() const { return _nwr - _nrd; }
    void rd_commit() { _nrd++; }
    void wr_int32(int32_t v) { _data[_nwr++ & _mask] = v; }
    int32_t rd_int32() { return _data[_nrd++ & _mask]; }

  private:
    int32_t* _data;
    int _nelm;
    int _mask;
    int _nwr;
    int _nrd;
  };

  // Queue of Netdata packets, from audio thread to network TX thread.
  class Lfq_packdata {
  public:
    Lfq_packdata(int nelm, int size) : _nwr(0), _nrd(0)
    {
      int k;
      for(k = 1; k < nelm; k <<= 1)
        ;
      _nelm = k;
      _mask = k - 1;
      _data = new Netdata*[k];
      for(int i = 0; i < k; i++) _data[i] = new Netdata(size);
    }
    ~Lfq_packdata()
    {
      for(int i = 0; i < _nelm; i++) delete _data[i];
      delete[] _data;
    }
    void reset() { _nwr = _nrd = 0; }
    int nelm() const { return _nelm; }
    int wr_avail() const { return _nelm - _nwr + _nrd; }
    Netdata* wr_datap() { return _data[_nwr & _mask]; }
    void wr_commit() { _nwr++; }
    int rd_avail() const { return _nwr - _nrd; }
    Netdata* rd_datap() { return _data[_nrd & _mask]; }
    void rd_commit() { _nrd++; }

  private:
    Netdata** _data;
    int _nelm;
    int _mask;
    int _nwr;
    int _nrd;
  };

  // Queue of multichannel audio frames, from network RX to audio thread.
  // Supports block copy and random access.
  // Nfram will be rounded up to a power of 2.
  class Lfq_audio {
  public:
    Lfq_audio(int nfram, int nchan) : _nwr(0), _nrd(0)
    {
      int k;
      for(k = 16; k < nfram; k <<= 1)
        ;
      _nfram = k;
      _nchan = nchan;
      _mask = k - 1;
      _data = new float[_nchan * k];
    }
    ~Lfq_audio() { delete[] _data; }
    void reset()
    {
      _nwr = _nrd = 0;
      memset(_data, 0, _nfram * _nchan * sizeof(float));
    }
    int nfram() const { return _nfram; }
    int nchan() const { return _nchan; }
    int nwr() const { return _nwr; }
    int nrd() const { return _nrd; }
    int wr_avail() const { return _nfram - _nwr + _nrd; }
    int wr_linav() const { return _nfram - (_nwr & _mask); }
    float* wr_datap() { return _data + _nchan * (_nwr & _mask); }
    void wr_commit(int k) { _nwr += k; }
    int rd_avail() const { return _nwr - _nrd; }
    int rd_linav() const { return _nfram - (_nrd & _mask); }
    float* rd_datap() { return _data + _nchan * (_nrd & _mask); }
    void rd_commit(int k) { _nrd += k; }

  private:
    float* _data;
    int _nfram;
    int _nchan;
    int _mask;
    int _nwr;
    int _nrd;
  };

  /**
     \brief Semaphore with timed wait.

     On Linux a POSIX semaphore is used (sem_post is safe to call from the
     audio callback). On macOS, which lacks sem_timedwait(), the original
     zita-njbridge emulation with mutex and condition variable is used.
     On Windows, standard C++ mutex and condition variable are used.
   */
#if defined(__APPLE__)
  class Pxsema {
  public:
    Pxsema() : _count(0)
    {
      pthread_mutex_init(&_mutex, 0);
      pthread_cond_init(&_cond, 0);
    }
    ~Pxsema()
    {
      pthread_mutex_destroy(&_mutex);
      pthread_cond_destroy(&_cond);
    }
    Pxsema(const Pxsema&) = delete;
    Pxsema& operator=(const Pxsema&) = delete;
    void post()
    {
      pthread_mutex_lock(&_mutex);
      if(_count++ == 0) pthread_cond_signal(&_cond);
      pthread_mutex_unlock(&_mutex);
    }
    void wait()
    {
      pthread_mutex_lock(&_mutex);
      while(_count < 1) pthread_cond_wait(&_cond, &_mutex);
      _count--;
      pthread_mutex_unlock(&_mutex);
    }
    bool timedwait(double sec)
    {
      struct timespec ts;
      clock_gettime(CLOCK_REALTIME, &ts);
      ts.tv_sec += (time_t)floor(sec);
      ts.tv_nsec += (long)((sec - floor(sec)) * 1e9);
      while(ts.tv_nsec >= 1000000000L) {
        ts.tv_nsec -= 1000000000L;
        ++ts.tv_sec;
      }
      pthread_mutex_lock(&_mutex);
      bool got = true;
      while(_count < 1) {
        if(pthread_cond_timedwait(&_cond, &_mutex, &ts) != 0) {
          got = (_count >= 1);
          break;
        }
      }
      if(got) _count--;
      pthread_mutex_unlock(&_mutex);
      return got;
    }

  private:
    int _count;
    pthread_mutex_t _mutex;
    pthread_cond_t _cond;
  };
#elif defined(_WIN32)
  class Pxsema {
  public:
    Pxsema() : _count(0) {}
    Pxsema(const Pxsema&) = delete;
    Pxsema& operator=(const Pxsema&) = delete;
    void post()
    {
      std::lock_guard<std::mutex> lock(_mutex);
      if(_count++ == 0) _cond.notify_one();
    }
    void wait()
    {
      std::unique_lock<std::mutex> lock(_mutex);
      while(_count < 1) _cond.wait(lock);
      _count--;
    }
    bool timedwait(double sec)
    {
      std::unique_lock<std::mutex> lock(_mutex);
      bool got = _cond.wait_for(lock, std::chrono::duration<double>(sec),
                                [this]() { return _count >= 1; });
      if((!got) && (_count >= 1))
        got = true;  // Raced with a concurrent post().
      if(got)
        _count--;
      return got;
    }

  private:
    int _count;
    std::mutex _mutex;
    std::condition_variable _cond;
  };
#else
  class Pxsema {
  public:
    Pxsema() { sem_init(&_sema, 0, 0); }
    ~Pxsema() { sem_destroy(&_sema); }
    Pxsema(const Pxsema&) = delete;
    Pxsema& operator=(const Pxsema&) = delete;
    void post() { sem_post(&_sema); }
    void wait()
    {
      while((sem_wait(&_sema) != 0) && (errno == EINTR))
        ;
    }
    bool timedwait(double sec)
    {
      struct timespec ts;
      clock_gettime(CLOCK_REALTIME, &ts);
      ts.tv_sec += (time_t)floor(sec);
      ts.tv_nsec += (long)((sec - floor(sec)) * 1e9);
      while(ts.tv_nsec >= 1000000000L) {
        ts.tv_nsec -= 1000000000L;
        ++ts.tv_sec;
      }
      for(;;) {
        if(sem_timedwait(&_sema, &ts) == 0) return true;
        if(errno == EINTR) continue;
        return false;  // ETIMEDOUT or other error.
      }
    }

  private:
    sem_t _sema;
  };
#endif

  /**
     \brief POSIX thread with optional real-time scheduling.

     If real-time scheduling is requested but not permitted, the thread
     is started with default scheduling instead. On Windows, which does
     not implement POSIX real-time scheduling, a best-effort increased
     thread priority is applied instead.
   */
  class Thread {
  public:
    virtual ~Thread() {}
    virtual void thr_main() = 0;
    bool thr_start(int policy, int priority, size_t stacksize = 0)
    {
#ifdef _WIN32
      // Windows has no POSIX real-time scheduling. Remember the
      // request and apply a best-effort thread priority instead.
      _rt_requested =
          ((policy == SCHED_FIFO) || (policy == SCHED_RR)) && (priority > 0);
      pthread_attr_t attr;
      pthread_attr_init(&attr);
      if(stacksize > 0) pthread_attr_setstacksize(&attr, stacksize);
      int rv = pthread_create(&_tid, &attr, _entry, this);
      pthread_attr_destroy(&attr);
      _running = (rv == 0);
      return _running;
#else
      pthread_attr_t attr;
      pthread_attr_init(&attr);
      if(stacksize > 0) pthread_attr_setstacksize(&attr, stacksize);
      bool rt = false;
      if((policy == SCHED_FIFO) || (policy == SCHED_RR)) {
        struct sched_param sp;
        sp.sched_priority = priority;
        if((pthread_attr_setschedpolicy(&attr, policy) == 0) &&
           (pthread_attr_setschedparam(&attr, &sp) == 0) &&
           (pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED) == 0))
          rt = true;
      }
      int rv = pthread_create(&_tid, &attr, _entry, this);
      if((rv != 0) && rt) {
        // Real-time scheduling not permitted, retry with defaults.
        pthread_attr_init(&attr);
        if(stacksize > 0) pthread_attr_setstacksize(&attr, stacksize);
        rv = pthread_create(&_tid, &attr, _entry, this);
      }
      pthread_attr_destroy(&attr);
      _running = (rv == 0);
      return _running;
#endif
    }
    void thr_join()
    {
      if(_running) {
        pthread_join(_tid, nullptr);
        _running = false;
      }
    }
    bool thr_running() const { return _running; }

  private:
    static void* _entry(void* arg)
    {
#ifdef _WIN32
      if(static_cast<Thread*>(arg)->_rt_requested)
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
#endif
      static_cast<Thread*>(arg)->thr_main();
      return nullptr;
    }
    pthread_t _tid;
    bool _running = false;
#ifdef _WIN32
    bool _rt_requested = false;
#endif
  };

  /**
     \brief UDP address wrapper (IPv4/IPv6), ported from zita-njbridge
     zsockets.h/zsockets.cc.
   */
  class Sockaddr {
  public:
    Sockaddr(int family = AF_UNSPEC) { reset(family); }

    void reset(int family = AF_UNSPEC)
    {
      memset(_data, 0, sizeof(_data));
      if(family == AF_INET)
        ((sockaddr_in*)_data)->sin_family = AF_INET;
      else if(family == AF_INET6)
        ((sockaddr_in6*)_data)->sin6_family = AF_INET6;
    }

    /** Resolve address. A null or empty address with AI_PASSIVE resolves
     *  to the "any" address. Returns 0 on success, -1 on error. */
    int set_addr(int family, int socktype, int protocol, const char* address)
    {
      struct addrinfo hint, *res;
      memset(&hint, 0, sizeof(hint));
      hint.ai_family = family;
      hint.ai_socktype = socktype;
      hint.ai_protocol = protocol;
      hint.ai_flags = AI_PASSIVE;
      if(getaddrinfo(address, nullptr, &hint, &res) != 0) return -1;
      bool found = false;
      for(struct addrinfo* a = res; a; a = a->ai_next) {
        if((family != AF_UNSPEC) && (a->ai_family != family)) continue;
        memcpy(_data, a->ai_addr,
               std::min<size_t>(a->ai_addrlen, sizeof(_data)));
        found = true;
        break;
      }
      freeaddrinfo(res);
      return found ? 0 : -1;
    }

    void set_port(int port)
    {
      if(family() == AF_INET)
        ((sockaddr_in*)_data)->sin_port = htons(port);
      else if(family() == AF_INET6)
        ((sockaddr_in6*)_data)->sin6_port = htons(port);
    }

    int get_port() const
    {
      if(family() == AF_INET)
        return ntohs(((const sockaddr_in*)_data)->sin_port);
      if(family() == AF_INET6)
        return ntohs(((const sockaddr_in6*)_data)->sin6_port);
      return 0;
    }

    int get_addr(char* address, int len) const
    {
      return getnameinfo(sa_ptr(), sa_len(), address, len, nullptr, 0,
                         NI_NUMERICHOST);
    }

    int family() const { return ((const sockaddr*)_data)->sa_family; }

    bool is_multicast() const
    {
      if(family() == AF_INET) {
        uint32_t a = ntohl(((const sockaddr_in*)_data)->sin_addr.s_addr);
        return (a >> 28) == 0xE;
      }
      if(family() == AF_INET6)
        return ((const sockaddr_in6*)_data)->sin6_addr.s6_addr[0] == 0xFF;
      return false;
    }

    // For use by socket library calls.
    sockaddr* sa_ptr() const { return (sockaddr*)_data; }
    socklen_t sa_len() const
    {
      switch(family()) {
      case AF_INET: return sizeof(sockaddr_in);
      case AF_INET6: return sizeof(sockaddr_in6);
      default: return sizeof(sockaddr_storage);
      }
    }

  private:
    char _data[sizeof(sockaddr_storage)];
  };

  /** Resolve an interface name to its IPv4 address. On Windows, the
   *  adapter name or the friendly name of the adapter is matched. */
#ifdef _WIN32
  inline bool get_iface_addr(const char* iface, struct in_addr* a)
  {
    // Replaces getifaddrs(): enumerate the IPv4 adapters of the system.
    ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST |
                  GAA_FLAG_SKIP_DNS_SERVER;
    ULONG bufsize = 15 * 1024;
    std::vector<char> buffer(bufsize);
    PIP_ADAPTER_ADDRESSES aa = (PIP_ADAPTER_ADDRESSES)buffer.data();
    ULONG rv = GetAdaptersAddresses(AF_INET, flags, nullptr, aa, &bufsize);
    if(rv == ERROR_BUFFER_OVERFLOW) {
      buffer.resize(bufsize);
      aa = (PIP_ADAPTER_ADDRESSES)buffer.data();
      rv = GetAdaptersAddresses(AF_INET, flags, nullptr, aa, &bufsize);
    }
    if(rv != NO_ERROR) return false;
    for(IP_ADAPTER_ADDRESSES* p = aa; p; p = p->Next) {
      bool match = false;
      if(p->AdapterName && (strcmp(p->AdapterName, iface) == 0))
        match = true;
      if((!match) && p->FriendlyName) {
        char friendly[256];
        int n = WideCharToMultiByte(CP_UTF8, 0, p->FriendlyName, -1, friendly,
                                    sizeof(friendly), nullptr, nullptr);
        if((n > 0) && (strcmp(friendly, iface) == 0))
          match = true;
      }
      if(match) {
        for(IP_ADAPTER_UNICAST_ADDRESS* u = p->FirstUnicastAddress; u;
            u = u->Next) {
          if(u->Address.lpSockaddr &&
             (u->Address.lpSockaddr->sa_family == AF_INET)) {
            *a = ((sockaddr_in*)u->Address.lpSockaddr)->sin_addr;
            return true;
          }
        }
      }
    }
    return false;
  }
#else
  inline bool get_iface_addr(const char* iface, struct in_addr* a)
  {
    struct ifaddrs* ifap = nullptr;
    if(getifaddrs(&ifap) != 0) return false;
    bool ok = false;
    for(struct ifaddrs* ia = ifap; ia; ia = ia->ifa_next) {
      if(ia->ifa_addr && (ia->ifa_addr->sa_family == AF_INET) &&
         (strcmp(ia->ifa_name, iface) == 0)) {
        *a = ((sockaddr_in*)ia->ifa_addr)->sin_addr;
        ok = true;
        break;
      }
    }
    freeifaddrs(ifap);
    return ok;
  }
#endif

  /** Resolve an interface name to an interface index, for IPv6
   *  multicast. Returns 0 if the interface was not found. */
  inline unsigned int get_iface_index(const char* iface)
  {
#ifdef _WIN32
    // Replaces if_nametoindex(): enumerate the adapters of the system.
    if((!iface) || (!*iface)) return 0;
    ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST |
                  GAA_FLAG_SKIP_DNS_SERVER | GAA_FLAG_SKIP_UNICAST;
    ULONG bufsize = 15 * 1024;
    std::vector<char> buffer(bufsize);
    PIP_ADAPTER_ADDRESSES aa = (PIP_ADAPTER_ADDRESSES)buffer.data();
    ULONG rv = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, aa, &bufsize);
    if(rv == ERROR_BUFFER_OVERFLOW) {
      buffer.resize(bufsize);
      aa = (PIP_ADAPTER_ADDRESSES)buffer.data();
      rv = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, aa, &bufsize);
    }
    if(rv != NO_ERROR) return 0;
    for(IP_ADAPTER_ADDRESSES* p = aa; p; p = p->Next) {
      bool match = false;
      if(p->AdapterName && (strcmp(p->AdapterName, iface) == 0))
        match = true;
      if((!match) && p->FriendlyName) {
        char friendly[256];
        int n = WideCharToMultiByte(CP_UTF8, 0, p->FriendlyName, -1, friendly,
                                    sizeof(friendly), nullptr, nullptr);
        if((n > 0) && (strcmp(friendly, iface) == 0))
          match = true;
      }
      if(match)
        return (p->Ipv6IfIndex != 0) ? (unsigned int)p->Ipv6IfIndex
                                     : (unsigned int)p->IfIndex;
    }
    return 0;
#else
    return if_nametoindex(iface);
#endif
  }

  /** Close a socket (closesocket() on Windows, close() elsewhere). */
  inline int sock_close(sockfd_t fd)
  {
#ifdef _WIN32
    return closesocket(fd);
#else
    return ::close(fd);
#endif
  }

  /** Open a datagram socket, optionally binding to local and/or
   *  connecting to a remote address. */
  inline sockfd_t sock_open_dgram(Sockaddr* remote, Sockaddr* local)
  {
    int fam = AF_UNSPEC;
    if(local)
      fam = local->family();
    else if(remote)
      fam = remote->family();
    sockfd_t fd = socket(fam, SOCK_DGRAM, 0);
    if(fd == sock_invalid) return sock_invalid;
    if(local && bind(fd, local->sa_ptr(), local->sa_len())) {
      sock_close(fd);
      return sock_invalid;
    }
    if(remote && connect(fd, remote->sa_ptr(), remote->sa_len())) {
      sock_close(fd);
      return sock_invalid;
    }
    return fd;
  }

  /** Open a connected datagram socket for sending to a multicast
   *  group. The interface is given by name (or by dotted IP address for
   *  IPv4). */
  inline sockfd_t sock_open_mcsend(Sockaddr* addr, const char* iface, int loop,
                                   int hops)
  {
    sockfd_t fd = socket(addr->family(), SOCK_DGRAM, 0);
    if(fd == sock_invalid) return sock_invalid;
    if(addr->family() == AF_INET) {
      struct in_addr ifaddr;
      ifaddr.s_addr = INADDR_ANY;
      if(iface && *iface) {
        if(inet_pton(AF_INET, iface, &ifaddr) != 1 &&
           !get_iface_addr(iface, &ifaddr)) {
          sock_close(fd);
          return sock_invalid;
        }
        setsockopt(fd, IPPROTO_IP, IP_MULTICAST_IF, (const char*)&ifaddr,
                   sizeof(ifaddr));
      }
      unsigned char l = loop ? 1 : 0;
      setsockopt(fd, IPPROTO_IP, IP_MULTICAST_LOOP, (const char*)&l, 1);
      unsigned char h = (unsigned char)hops;
      setsockopt(fd, IPPROTO_IP, IP_MULTICAST_TTL, (const char*)&h, 1);
    } else if(addr->family() == AF_INET6) {
      unsigned int ifidx = 0;
      if(iface && *iface) {
        ifidx = get_iface_index(iface);
        if(ifidx == 0) {
          sock_close(fd);
          return sock_invalid;
        }
        setsockopt(fd, IPPROTO_IPV6, IPV6_MULTICAST_IF, (const char*)&ifidx,
                   sizeof(ifidx));
      }
      unsigned char l = loop ? 1 : 0;
      setsockopt(fd, IPPROTO_IPV6, IPV6_MULTICAST_LOOP, (const char*)&l, 1);
      int h = hops;
      setsockopt(fd, IPPROTO_IPV6, IPV6_MULTICAST_HOPS, (const char*)&h,
                 sizeof(h));
    }
    if(connect(fd, addr->sa_ptr(), addr->sa_len())) {
      sock_close(fd);
      return sock_invalid;
    }
    return fd;
  }

  /** Open a datagram socket bound to the port of a multicast group and
   *  join the group on the given interface. */
  inline sockfd_t sock_open_mcrecv(Sockaddr* addr, const char* iface)
  {
    sockfd_t fd = socket(addr->family(), SOCK_DGRAM, 0);
    if(fd == sock_invalid) return sock_invalid;
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, (const char*)&one, sizeof(one));
    // Bind to "any":port, then join the group.
    Sockaddr b(*addr);
    if(b.family() == AF_INET)
      ((sockaddr_in*)b.sa_ptr())->sin_addr.s_addr = INADDR_ANY;
    else if(b.family() == AF_INET6)
      ((sockaddr_in6*)b.sa_ptr())->sin6_addr = in6addr_any;
    if(bind(fd, b.sa_ptr(), b.sa_len())) {
      sock_close(fd);
      return sock_invalid;
    }
    if(b.family() == AF_INET) {
      struct ip_mreq mreq;
      mreq.imr_multiaddr = ((sockaddr_in*)addr->sa_ptr())->sin_addr;
      if(iface && *iface) {
        if(!get_iface_addr(iface, &mreq.imr_interface)) {
          sock_close(fd);
          return sock_invalid;
        }
      } else {
        mreq.imr_interface.s_addr = INADDR_ANY;
      }
      if(setsockopt(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, (const char*)&mreq,
                    sizeof(mreq))) {
        sock_close(fd);
        return sock_invalid;
      }
    } else if(b.family() == AF_INET6) {
      struct ipv6_mreq mreq;
      mreq.ipv6mr_multiaddr = ((sockaddr_in6*)addr->sa_ptr())->sin6_addr;
      mreq.ipv6mr_interface = 0;
      if(iface && *iface) {
        mreq.ipv6mr_interface = get_iface_index(iface);
        if(mreq.ipv6mr_interface == 0) {
          sock_close(fd);
          return sock_invalid;
        }
      }
      if(setsockopt(fd, IPPROTO_IPV6, IPV6_JOIN_GROUP, (const char*)&mreq,
                    sizeof(mreq))) {
        sock_close(fd);
        return sock_invalid;
      }
    }
    return fd;
  }

  /** Receive a datagram, storing the sender address if requested. */
  inline int sock_recvfm(sockfd_t fd, void* data, size_t size, Sockaddr* addr)
  {
    socklen_t slen = sizeof(sockaddr_storage);
    return (int)recvfrom(fd, (char*)data, (int)size, 0,
                         addr ? addr->sa_ptr() : nullptr,
                         addr ? &slen : nullptr);
  }

  /** Wait until the socket has data available, or until the timeout
   *  (in seconds) expires. Returns true if data can be received. Used
   *  to make blocking receives interruptible: shutdown() does not
   *  unblock a connectionless socket on all platforms (e.g. on
   *  Windows), so the receive threads poll with a timeout. */
  inline bool sock_wait_readable(sockfd_t fd, double sec)
  {
    fd_set fds;
    FD_ZERO(&fds);
    FD_SET(fd, &fds);
    struct timeval tv;
    tv.tv_sec = (long)floor(sec);
    tv.tv_usec = (long)((sec - floor(sec)) * 1e6);
    return select((int)fd + 1, &fds, nullptr, nullptr, &tv) > 0;
  }

  /**
     \brief Network transmit thread, ported from zita-njbridge nettx.cc.

     Woken by the audio callback via trigger(), it sends one audio packet
     from the packet queue, or otherwise a keep-alive descriptor packet
     (with an updated timestamp if available). A timeout of 0.5 s replaces
     the keep-alive trigger of the original main() loop.

     The socket is owned by the caller: it is closed by the owner after
     thr_join(), not by the thread.
   */
  class Nettx : public Thread {
  public:
    Nettx() {}

    int start(Lfq_packdata* packq, Lfq_timedata* timeq, Netdata* descpack,
              sockfd_t sockfd, int rtprio)
    {
      _packq = packq;
      _timeq = timeq;
      _descpack = descpack;
      _sockfd = sockfd;
      return thr_start(SCHED_FIFO, rtprio, 0x10000) ? 0 : 1;
    }

    void stop()
    {
      _stop = true;
      _sema.post();
    }

    void trigger() { _sema.post(); }

  private:
    void thr_main() override
    {
      double t_desc = -1e9;  // Time of the last descriptor packet.
      while(true) {
        _sema.timedwait(0.5);
        if(_stop) {
          _descpack->set_flags(Netdata::FL_TERM);
          (void)send(_sockfd, (char*)_descpack->data(), _descpack->dlen(), 0);
          return;
        }
        double t = tnow();
        bool sent_desc = false;
        if(_packq->rd_avail() > 0) {
          Netdata* D = _packq->rd_datap();
          (void)send(_sockfd, (char*)D->data(), D->dlen(), 0);
          _packq->rd_commit();
        } else {
          if(_timeq->rd_avail() > 0) {
            Timedata* M = _timeq->rd_datap();
            _descpack->set_tmark(M->_count, M->_tsecs, M->_tfrac);
            _timeq->rd_commit();
          }
          (void)send(_sockfd, (char*)_descpack->data(), _descpack->dlen(), 0);
          sent_desc = true;
        }
        // Periodic keep-alive descriptor packet. The original tool sends
        // these from its main loop, and a receiver can only start a
        // session (or re-synchronize) while such packets arrive. With
        // continuous audio every semaphore wake carries an audio packet
        // (the audio thread commits the packet before triggering), so
        // the timeout above never fires and the descriptor must be sent
        // by timer as well. Receivers ignore descriptor packets during
        // an active session, so the interleaving is harmless.
        if((!sent_desc) && (t - t_desc >= 0.5)) {
          if(_timeq->rd_avail() > 0) {
            Timedata* M = _timeq->rd_datap();
            _descpack->set_tmark(M->_count, M->_tsecs, M->_tfrac);
            _timeq->rd_commit();
          }
          (void)send(_sockfd, (char*)_descpack->data(), _descpack->dlen(), 0);
          sent_desc = true;
        }
        if(sent_desc)
          t_desc = t;
      }
    }

    Lfq_packdata* _packq = nullptr;
    Lfq_timedata* _timeq = nullptr;
    Netdata* _descpack = nullptr;
    sockfd_t _sockfd = sock_invalid;
    std::atomic<bool> _stop{false};
    Pxsema _sema;
  };

  /**
     \brief Network receive thread, ported from zita-njbridge netrx.cc.

     The thread owns its socket: it (re)opens it as required and closes it
     when stopped or when a session ends. It loops over sessions: wait for
     an audio descriptor packet, publish the session parameters via
     atomics, then receive audio packets until the sender terminates
     (FL_TERM), the socket fails, or the plugin is released.

     Commands from the audio callback arrive via commq (WAIT/PROC), timing
     data for the audio callback is returned via timeq. As in the original
     code, the audio queue is written without checking the fill state: it
     may overrun on purpose, the control loop relies on the read and write
     counters remaining valid.
   */
  class Netrx : public Thread {
  public:
    enum { WAIT, PROC, TERM, FAIL };

    // Session parameters, published by this thread when an audio
    // descriptor packet arrives. session_id is incremented after the
    // parameters are updated. session_active is true while audio
    // packets of a session are being received (i.e. between the
    // descriptor packet and the session end).
    std::atomic<int> tx_fsamp{0};
    std::atomic<int> tx_fsize{0};
    std::atomic<int> tx_psmax{0};
    std::atomic<uint32_t> session_id{0};
    std::atomic<bool> session_active{false};

    Netrx() : _desc(1500) {}
    ~Netrx() { stop(); }

    /** Set the receive address (multicast group or local address to
     *  bind) and the optional multicast interface name. */
    void set_addr(const Sockaddr& A, const char* iface)
    {
      _A = A;
      _iface = iface ? iface : "";
      _multicast = A.is_multicast();
    }

    /** Open the socket. Called by the plugin before start(); the thread
     *  reopens the socket itself when a session ends. */
    sockfd_t open_socket()
    {
      if(_sockfd != sock_invalid) return _sockfd;
      _sockfd = _multicast ? sock_open_mcrecv(&_A, _iface.c_str())
                           : sock_open_dgram(nullptr, &_A);
      return _sockfd;
    }

    int start(Lfq_audio* audioq, Lfq_int32* commq, Lfq_timedata* timeq,
              const int* chlist, int rtprio)
    {
      _audioq = audioq;
      _commq = commq;
      _timeq = timeq;
      _chlist = chlist;
      return thr_start(SCHED_FIFO, rtprio, 0x10000) ? 0 : 1;
    }

    /** Stop the thread. Unblock the socket, the thread closes it before
     *  exiting. */
    void stop()
    {
      _stop = true;
      session_active = false;
      if(_sockfd != sock_invalid) {
#ifdef _WIN32
        shutdown(_sockfd, SD_BOTH);
#else
        shutdown(_sockfd, SHUT_RDWR);
#endif
      }
      if((!thr_running()) && (_sockfd != sock_invalid)) {
        sock_close(_sockfd);
        _sockfd = sock_invalid;
      }
    }

  private:
    void thr_main() override
    {
      while(!_stop) {
        if(_sockfd == sock_invalid) {
          _sockfd = open_socket();
          if(_sockfd == sock_invalid) {
            send(FAIL, 0, 0.0);
            msleep(1000);
            continue;
          }
          if(_stop) {
            sock_close(_sockfd);
            _sockfd = sock_invalid;
            break;
          }
        }
        // Wait for the audio descriptor packet of a new session. The
        // socket is polled with a timeout so that the thread notices
        // stop requests even if shutdown() cannot unblock a
        // connectionless socket.
        bool have_desc = false;
        while(!_stop && !have_desc) {
          if(!sock_wait_readable(_sockfd, 0.1)) {
            if(_stop) break;
            continue;
          }
          int rv = sock_recvfm(_sockfd, _desc.data(), _desc.size(), nullptr);
          if(rv <= 0) {
            if(_stop) break;
            send(FAIL, 0, 0.0);
            sock_close(_sockfd);
            _sockfd = sock_invalid;
            msleep(1000);
            break;
          }
          if(_desc.check_ptype() == Netdata::TY_ADESC) {
            int fs = _desc.get_fsamp();
            int fz = _desc.get_fsize();
            int ps = _desc.get_psmax();
            if(fs <= 0) continue;
            if(ps < 64) ps = 1500;
            if(_data)
              delete _data;
            _data = new Netdata(ps);
            tx_psmax = ps;
            tx_fsize = fz;
            tx_fsamp = fs;
            // DLL filter coefficients for this session.
            _dt = (double)fz / fs;
            _w1 = 6.28 * 0.05 * _dt;
            _w2 = _w1 * _w1;
            _w1 *= 3.0;
            session_id++;
            have_desc = true;
          }
        }
        if(_stop || !have_desc) continue;
        // Receive audio packets until the sender terminates, the socket
        // fails, or the plugin is released.
        session_active = true;
        _state = WAIT;
        _first = true;
        while(!_stop && _state < TERM) {
          if(!sock_wait_readable(_sockfd, 0.1)) {
            if(_stop) break;
            continue;
          }
          int rv = sock_recvfm(_sockfd, _data->data(), _data->size(), nullptr);
          double tr = tnow();
          if(rv <= 0) {
            _state = FAIL;
            send(_state, 0, 0.0);
            break;
          }
          // Basic packet validity check.
          int pt = _data->check_ptype();
          if(pt < 0) continue;
          // Check for termination or suspend.
          int fl = _data->get_flags();
          if(fl & Netdata::FL_TERM) {
            _state = TERM;
            send(_state, 0, 0.0);
            break;
          }
          if(fl & Netdata::FL_SUSP) {
            _state = WAIT;
            send(_state, 0, 0.0);
            continue;
          }
          // Ignore packet if not sample data.
          if(pt != Netdata::TY_ADATA) continue;
          // Check for commands from the audio thread.
          if(_commq->rd_avail()) {
            _state = _commq->rd_int32();
            if(_state == PROC) _first = true;
          }
          // Ignore data if not yet active.
          if(_state != PROC) continue;
          // Apply timing correction from sender.
          tr -= 1e-6 * _data->get_dtime();
          int fc = _data->get_count();
          if(_first) {
            // First packet must be a timed one.
            if(fl & Netdata::FL_TIMED) {
              _first = false;
              _audioq->wr_commit(fc);
              _t0 = tr;
            } else {
              continue;
            }
          } else {
            // Check frame count continuity.
            int dc = fc - _audioq->nwr();
            if(dc > 0) {
              // Missing frames, replace by silence.
              write_zeros(dc);
              _t0 = tdiff(_t0, -dc / (double)tx_fsamp.load());
            } else if(dc < 0) {
              // Packet out of order, already replaced by silence.
              continue;
            }
            if(fl & Netdata::FL_TIMED) {
              // Update the DLL.
              double err = tdiff(tr, _t0);
              if(err > _dt) err = _dt;
              if(err < -_dt) err = -_dt;
              _t0 += _w1 * err;
              _dt += _w2 * err;
            }
          }
          if(fl & Netdata::FL_TIMED) {
            // Send timing data to the audio thread.
            send(_state, _audioq->nwr(), _t0);
            _t0 = tdiff(_t0, -_dt);
          }
          // Write samples to queue.
          write_audio(_data);
        }
        // Session finished: close the socket and wait for a new
        // descriptor on a fresh one.
        session_active = false;
        sock_close(_sockfd);
        _sockfd = sock_invalid;
      }
      if(_sockfd != sock_invalid) {
        sock_close(_sockfd);
        _sockfd = sock_invalid;
      }
      delete _data;
      _data = nullptr;
    }

    void send(int flags, int32_t count, double tjack)
    {
      if(_timeq->wr_avail() > 0) {
        Timedata* D = _timeq->wr_datap();
        D->_flags = flags;
        D->_count = count;
        D->_tjack = tjack;
        D->_tsecs = 0;
        D->_tfrac = 0;
        _timeq->wr_commit();
      }
    }

    // The following two functions write data to the audio queue. Note
    // that we do *not* check the queue's fill state, and it may overrun.
    // This is entirely intentional, see the class documentation.
    int write_audio(Netdata* D)
    {
      int i, j, c, n, k;
      int nfp, ncp, ncq;
      float* q;

      nfp = D->get_nfram();
      ncp = D->get_nchan();
      ncq = _audioq->nchan();
      // This loop takes care of wraparound.
      for(n = nfp; n; n -= k) {
        q = _audioq->wr_datap();   // Audio queue write pointer.
        k = _audioq->wr_linav();   // Number of frames that can be
        if(k > n) k = n;           // written without wraparound.
        // Loop over all selected channels.
        for(j = 0; j < ncq; j++) {
          c = _chlist[j];
          if(c < ncp) {
            // Copy from packet to audio queue.
            D->get_audio(c, nfp - n, k, q, ncq);
          } else {
            // Channel not available, write zeros.
            for(i = 0; i < k; i++) q[i * ncq] = 0;
          }
          q++;
        }
        _audioq->wr_commit(k);  // Update audio queue state.
      }
      return nfp;
    }

    int write_zeros(int nfram)
    {
      int n, k;
      float* q;

      // This loop takes care of wraparound.
      for(n = nfram; n; n -= k) {
        q = _audioq->wr_datap();  // Audio queue write pointer.
        k = _audioq->wr_linav();  // Number of frames that can be
        if(k > n) k = n;          // written without wraparound.
        memset(q, 0, k * _audioq->nchan() * sizeof(float));
        _audioq->wr_commit(k);    // Update audio queue state.
      }
      return nfram;
    }

    Lfq_audio* _audioq = nullptr;
    Lfq_int32* _commq = nullptr;
    Lfq_timedata* _timeq = nullptr;
    const int* _chlist = nullptr;
    Sockaddr _A;
    std::string _iface;
    bool _multicast = false;
    sockfd_t _sockfd = sock_invalid;
    std::atomic<bool> _stop{false};
    Netdata _desc;   // Buffer for descriptor packets.
    Netdata* _data = nullptr;  // Buffer for audio packets (sized by psmax).
    int _state = WAIT;
    bool _first = true;
    double _t0 = 0;
    double _dt = 0;
    double _w1 = 0;
    double _w2 = 0;
  };

}  // namespace zitanjb

#endif

/*
 * Local Variables:
 * mode: c++
 * c-basic-offset: 2
 * indent-tabs-mode: nil
 * compile-command: "make -C .."
 * End:
 */
