/*
 * This file is part of the TASCAR software, see <http://tascar.org/>
 *
 * Copyright (c) 2018 Giso Grimm
 * Copyright (c) 2020 Giso Grimm
 * Copyright (c) 2021 Giso Grimm
 */
/**
   \file tascar_jackio.cc
   \ingroup apptascar
   \brief simultaneously play a sound file and record from jack
   \author Giso Grimm
   \date 2012

   \section license License (GPL)

   This program is free software; you can redistribute it and/or
   modify it under the terms of the GNU General Public License as
   published by the Free Software Foundation, either version 3 of
   the License, or (at your option) any later version.

   This program is distributed in the hope that it will be useful, but
   WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
   General Public License for more details.

   You should have received a copy of the GNU General Public License
   along with this program; if not, see <https://www.gnu.org/licenses/>.

*/

#include "cli.h"
#include "jackiowav.h"
#include <fstream>
#include <iostream>

void store_stats(const std::string& statname, jackio_t& jio)
{
  if(!statname.empty()) {
    std::ofstream ofs(statname.c_str());
    if(ofs.good()) {
      ofs << "cpuload " << jio.cpuload << std::endl;
      ofs << "xruns " << jio.xruns << std::endl;
    }
  }
}

int main(int argc, char** argv)
{
  try {
    const char* options = "fo:chus:d:vt:wn:";
    std::map<std::string, std::string> helpmap;
    helpmap["freewheeling"] =
        "Enable freewheeling mode (no real-time constraints)";
    helpmap["output-file"] = "Output sound file name";
    helpmap["jack-name"] = "Set JACK client name";
    helpmap["autoconnect"] = "Automatically connect to hardware ports";
    helpmap["unlink"] = "Unlink/delete input file after processing";
    helpmap["help"] = "Show this help message";
    helpmap["start"] = "Start time in seconds for transport";
    helpmap["wait"] = "Wait for transport to start";
    helpmap["duration"] = "Duration in seconds for recording (no input file)";
    helpmap["statistics"] = "File name to store statistics (CPU load, xruns)";
    helpmap["verbose"] = "Show more information on console";
    struct option long_options[] = {
        {"freewheeling", 0, 0, 'f'}, {"output-file", 1, 0, 'o'},
        {"jack-name", 1, 0, 'n'},    {"autoconnect", 0, 0, 'c'},
        {"unlink", 0, 0, 'u'},       {"help", 0, 0, 'h'},
        {"start", 1, 0, 's'},        {"wait", 0, 0, 'w'},
        {"duration", 1, 0, 'd'},     {"statistics", 1, 0, 't'},
        {"verbose", 0, 0, 'v'},      {0, 0, 0, 0}};
    int opt(0);
    int option_index(0);
    bool b_unlink(false);
    std::string ifname;
    std::string ofname;
    std::string jackname("tascar_jackio");
    int freewheel(0);
    int autoconnect(0);
    bool b_use_transport(false);
    bool b_use_inputfile(true);
    double start(0);
    bool wait(false);
    double duration(10);
    bool verbose(false);
    std::string statname("");
    std::vector<std::string> ports;
    while((opt = getopt_long(argc, argv, options, long_options,
                             &option_index)) != EOF) {
      switch(opt) {
      case '?':
        throw TASCAR::ErrMsg("Invalid option.");
        break;
      case ':':
        throw TASCAR::ErrMsg("Missing argument.");
        break;
      case 'f':
        freewheel = 1;
        break;
      case 'c':
        autoconnect = 1;
        break;
      case 'u':
        b_unlink = true;
        break;
      case 'o':
        ofname = optarg;
        break;
      case 'n':
        jackname = optarg;
        break;
      case 't':
        statname = optarg;
        break;
      case 's':
        start = atof(optarg);
        b_use_transport = true;
        break;
      case 'w':
        wait = true;
        break;
      case 'd':
        duration = atof(optarg);
        b_use_transport = true;
        b_use_inputfile = false;
        break;
      case 'h':
        // usage(long_options);
        TASCAR::app_usage(
            "tascar_jackio", long_options, "input.wav [ ports [...]]",
            "Play and record audio files via jack.\n\n"
            "The transport logic in this code allows synchronization with JACK's\n"
            "transport system, which is useful for coordinating playback and\n"
            "recording with other JACK clients or external control.\n\n"
            "To make the recording/playback wait until transport is started\n"
            "externally, use the '-w' or '--wait' option when running the\n"
            "program:\n\n"
            "   tascar_jackio -w -s 0 input.wav output.wav\n\n"
            "What happens when you use this option:\n\n"
            "  - The program will set up all connections and prepare for\n"
            "    recording/playback\n"
            "  - It will locate to the start position (specified with -s)\n"
            "  - It will NOT automatically start transport\n"
            "  - It will wait until transport is started externally (by another\n"
            "    JACK client or control application)",
            helpmap);
        return 0;
      case 'v':
        verbose = true;
      }
    }
    if(b_use_inputfile && (optind < argc))
      ifname = argv[optind++];
    while(optind < argc) {
      ports.push_back(argv[optind++]);
    }
    if(b_use_inputfile) {
      jackio_t jio(ifname, ofname, ports, jackname, freewheel, autoconnect,
                   verbose);
      if(b_use_transport)
        jio.set_transport_start(start, wait);
      jio.run();
      if(b_unlink)
        unlink(ifname.c_str());
      store_stats(statname, jio);
    } else {
      jackio_t jio(duration, ofname, ports, jackname, freewheel, autoconnect,
                   verbose);
      if(b_use_transport)
        jio.set_transport_start(start, wait);
      jio.run();
      store_stats(statname, jio);
    }
  }
  catch(const std::exception& e) {
    std::cerr << e.what() << std::endl;
    return 1;
  }
  catch(const char* e) {
    std::cerr << e << std::endl;
    return 1;
  }
  return 0;
}

/*
 * Local Variables:
 * mode: c++
 * c-basic-offset: 2
 * indent-tabs-mode: nil
 * compile-command: "make -C .."
 * End:
 */
