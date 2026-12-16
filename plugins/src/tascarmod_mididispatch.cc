/*
 * This file is part of the TASCAR software, see <http://tascar.org/>
 *
 * Copyright (c) 2018 Giso Grimm
 * Copyright (c) 2019 Giso Grimm
 * Copyright (c) 2020 Giso Grimm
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
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License, version 3 for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with TASCAR. If not, see <https://www.gnu.org/licenses/>.
 */

#include "alsamidicc.h"
#include "session.h"
#include <cctype>
#include <string>
#include <thread>
#include <vector>

// Helper function to convert a single hex character to its integer value (0-15)
char hex_char2int(char c)
{
  c = std::tolower(c);
  if(c >= '0' && c <= '9')
    return c - '0';
  if(c >= 'a' && c <= 'f')
    return c - 'a' + 10;

  // If we reach here, it was not a valid hex character
  throw std::invalid_argument("Invalid hexadecimal character");
}

// Main conversion function
std::vector<char> hex_string2bytes(const std::string& hexString)
{
  std::vector<char> bytes;

  // Handle empty string
  if(hexString.empty()) {
    return bytes;
  }
  // 1. Remove whitespace (optional, but often useful)
  std::string cleanHex;
  for(char c : hexString) {
    if(!std::isspace(c)) {
      cleanHex += c;
    }
  }
  // 2. Handle odd number of characters by prepending a '0'
  // e.g., "F" -> "0F", "123" -> "0123"
  if(cleanHex.length() % 2 != 0) {
    cleanHex.insert(0, 1, '0');
  }
  // 3. Iterate over the string in steps of 2
  for(size_t i = 0; i < cleanHex.length(); i += 2) {
    // Get the two characters representing the byte
    char c1 = cleanHex[i];
    char c2 = cleanHex[i + 1];
    // Validate characters before conversion
    if(!std::isxdigit(c1) || !std::isxdigit(c2)) {
      throw std::invalid_argument(
          "String contains non-hexadecimal characters.");
    }
    // Convert: (High nibble << 4) | Low nibble
    unsigned char byte = (hex_char2int(c1) << 4) | hex_char2int(c2);
    bytes.push_back(byte);
  }
  return bytes;
}

class m_msg_t {
public:
  enum mode_t { mtrigger, mfloat };
  m_msg_t();
  m_msg_t(const m_msg_t&);
  m_msg_t& operator=(const m_msg_t&);
  ~m_msg_t();
  void parse(TASCAR::xml_element_t& e);
  void set_floataction(const std::string& path, float vmin, float vmax);
  void set_triggeraction(const std::string& path, float vmin, float vmax);
  void append_data(const std::string&);
  void updatemsg(TASCAR::osc_server_t* srv, int val);
  std::string path;
  lo_message msg = NULL;
  float min = 0.0f;
  float max = 127.0f;

private:
  mode_t bmode = mtrigger;
  void set_mode(mode_t m);
};

// Launchpad script run a script when triggered or toggled, and set the LED
// status of the corresponding button.
class lp_script_t {
public:
  lp_script_t() {};
  float min = 0.0f;
  float max = 127.0f;
  uint16_t val_on = 0;  //< LED value after trigger
  uint16_t val_off = 0; //< LED value when inactive (other action was triggered)
  std::string param_on = "";  //< script name for trigger or true state
  std::string param_off = ""; //< script name for false state
  bool is_toggle = false;
  bool state = false;
  m_msg_t msg_on;
  m_msg_t msg_off;
};

m_msg_t::m_msg_t()
{
  msg = lo_message_new();
}

m_msg_t::~m_msg_t()
{
  if(msg)
    lo_message_free(msg);
}

m_msg_t::m_msg_t(const m_msg_t& src)
{
  msg = lo_message_clone(src.msg);
  bmode = src.bmode;
  path = src.path;
  min = src.min;
  max = src.max;
}

m_msg_t& m_msg_t::operator=(const m_msg_t& src)
{
  if(msg)
    lo_message_free(msg);
  msg = lo_message_clone(src.msg);
  bmode = src.bmode;
  path = src.path;
  min = src.min;
  max = src.max;
  return *this;
}

void m_msg_t::parse(TASCAR::xml_element_t& e)
{
  std::string mode = "trigger";
  e.GET_ATTRIBUTE(mode, "", "message mode, float|trigger");
  bmode = mtrigger;
  if(mode == "float")
    bmode = mfloat;
  if(mode == "trigger")
    bmode = mtrigger;
  set_mode(bmode);
  e.GET_ATTRIBUTE(path, "", "OSC path");
  e.GET_ATTRIBUTE(min, "", "lower bound");
  e.GET_ATTRIBUTE(max, "", "upper bound");
  for(auto& sne : tsccfg::node_get_children(e.e, "f")) {
    TASCAR::xml_element_t tsne(sne);
    double v(0);
    tsne.GET_ATTRIBUTE(v, "", "float value");
    lo_message_add_float(msg, v);
  }
  for(auto& sne : tsccfg::node_get_children(e.e, "i")) {
    TASCAR::xml_element_t tsne(sne);
    int32_t v(0);
    tsne.GET_ATTRIBUTE(v, "", "int value");
    lo_message_add_int32(msg, v);
  }
  for(auto& sne : tsccfg::node_get_children(e.e, "s")) {
    TASCAR::xml_element_t tsne(sne);
    std::string v("");
    tsne.GET_ATTRIBUTE(v, "", "string value");
    lo_message_add_string(msg, v.c_str());
  }
}

void m_msg_t::set_mode(mode_t bm)
{
  if(msg)
    lo_message_free(msg);
  msg = lo_message_new();
  bmode = bm;
  if(bmode == mfloat)
    lo_message_add_float(msg, 1.0f);
}

void m_msg_t::set_floataction(const std::string& path_, float vmin, float vmax)
{
  set_mode(mfloat);
  path = path_;
  min = vmin;
  max = vmax;
}

void m_msg_t::set_triggeraction(const std::string& path_, float vmin,
                                float vmax)
{
  set_mode(mtrigger);
  path = path_;
  min = vmin;
  max = vmax;
}

void m_msg_t::append_data(const std::string& d)
{
  std::vector<std::string> data = TASCAR::str2vecstr(d);
  for(const auto& s : data) {
    char* p(NULL);
    float val(strtof(s.c_str(), &p));
    if(*p) {
      lo_message_add_string(msg, s.c_str());
    } else {
      lo_message_add_float(msg, val);
    }
  }
}

void m_msg_t::updatemsg(TASCAR::osc_server_t* srv, int val)
{
  switch(bmode) {
  case mtrigger:
    if(((float)val >= min) && ((float)val <= max))
      srv->dispatch_data_message(path.c_str(), msg);
    break;
  case mfloat:
    auto oscmsgargv = lo_message_get_argv(msg);
    oscmsgargv[0]->f = (float)val / 127.0f * (max - min) + min;
    srv->dispatch_data_message(path.c_str(), msg);
    break;
  }
}

class mididispatch_vars_t : public TASCAR::module_base_t {
public:
  mididispatch_vars_t(const TASCAR::module_cfg_t& cfg);

protected:
  bool dumpmsg = true;
  std::string name = "mididispatch";
  std::string copyurl = "";
  std::string copynotepath = "/note";
  std::string copyccpath = "/cc";
  bool oscinput = false;
};

mididispatch_vars_t::mididispatch_vars_t(const TASCAR::module_cfg_t& cfg)
    : module_base_t(cfg)
{
  GET_ATTRIBUTE_BOOL(dumpmsg, "Dump all unrecognized messages to console");
  GET_ATTRIBUTE(name, "", "ALSA MIDI name");
  if(name.empty())
    throw TASCAR::ErrMsg("Invalid (empty) ALSA MIDI name");
  GET_ATTRIBUTE(copyurl, "", "OSC URL to copy outgoing MIDI messages to.");
  GET_ATTRIBUTE(copynotepath, "", "OSC path for copied note events");
  GET_ATTRIBUTE(copyccpath, "", "OSC path for copied CC events");
  GET_ATTRIBUTE_BOOL(oscinput, "Create additional OSC inputs");
}

class mididispatch_t : public mididispatch_vars_t, public TASCAR::midi_ctl_t {
public:
  mididispatch_t(const TASCAR::module_cfg_t& cfg);
  ~mididispatch_t();
  void configure();
  void release();
  void add_variables(TASCAR::osc_server_t* srv);
  virtual void emit_event(int channel, int param, int value);
  virtual void emit_event_note(int channel, int pitch, int velocity);
  virtual void emit_event_mmc(uint8_t deviceid, uint8_t cmd);
  void validate_attributes(std::string& msg) const;
  void send_midi_(int channel, int param, int value)
  {
    send_midi(channel, param, value);
    if(copytarget)
      lo_send(copytarget, copyccpath.c_str(), "iii", channel, param, value);
  }
  void send_midi_note_(int channel, int param, int value)
  {
    send_midi_note(channel, param, value);
    if(copytarget)
      lo_send(copytarget, copynotepath.c_str(), "iii", channel, param, value);
  }
  static int osc_sendcc(const char*, const char*, lo_arg** argv, int,
                        lo_message, void* user_data)
  {
    ((mididispatch_t*)user_data)
        ->send_midi_(argv[0]->i, argv[1]->i, argv[2]->i);
    return 0;
  }
  static int osc_sendnote(const char*, const char*, lo_arg** argv, int,
                          lo_message, void* user_data)
  {
    ((mididispatch_t*)user_data)
        ->send_midi_note_(argv[0]->i, argv[1]->i, argv[2]->i);
    return 0;
  }
  static int osc_rec_cc(const char*, const char*, lo_arg** argv, int,
                        lo_message, void* user_data)
  {
    ((mididispatch_t*)user_data)
        ->emit_event(argv[0]->i, argv[1]->i, argv[2]->i);
    return 0;
  }
  static int osc_rec_note(const char*, const char*, lo_arg** argv, int,
                          lo_message, void* user_data)
  {
    ((mididispatch_t*)user_data)
        ->emit_event_note(argv[0]->i, argv[1]->i, argv[2]->i);
    return 0;
  }
  void add_cc_floataction(uint8_t channel, uint8_t param,
                          const std::string& path, float min, float max,
                          const std::string& xpar);
  static int osc_cc_floataction(const char*, const char*, lo_arg** argv,
                                int argc, lo_message, void* user_data)
  {
    if(argc == 6)
      ((mididispatch_t*)user_data)
          ->add_cc_floataction(argv[0]->i, argv[1]->i, &(argv[2]->s),
                               argv[3]->f, argv[4]->f, &(argv[5]->s));
    if(argc == 5)
      ((mididispatch_t*)user_data)
          ->add_cc_floataction(argv[0]->i, argv[1]->i, &(argv[2]->s),
                               argv[3]->f, argv[4]->f, "");
    return 0;
  }
  void add_note_floataction(uint8_t channel, uint8_t param,
                            const std::string& path, float min, float max,
                            const std::string& xpar);
  static int osc_note_floataction(const char*, const char*, lo_arg** argv,
                                  int argc, lo_message, void* user_data)
  {
    if(argc == 6)
      ((mididispatch_t*)user_data)
          ->add_note_floataction(argv[0]->i, argv[1]->i, &(argv[2]->s),
                                 argv[3]->f, argv[4]->f, &(argv[5]->s));
    if(argc == 5)
      ((mididispatch_t*)user_data)
          ->add_note_floataction(argv[0]->i, argv[1]->i, &(argv[2]->s),
                                 argv[3]->f, argv[4]->f, "");
    return 0;
  }
  void add_cc_triggeraction(uint8_t channel, uint8_t param,
                            const std::string& path, float min, float max,
                            const std::string& xpar);
  static int osc_cc_triggeraction(const char*, const char*, lo_arg** argv,
                                  int argc, lo_message, void* user_data)
  {
    if(argc == 6)
      ((mididispatch_t*)user_data)
          ->add_cc_triggeraction(argv[0]->i, argv[1]->i, &(argv[2]->s),
                                 argv[3]->i, argv[4]->i, &(argv[5]->s));
    if(argc == 5)
      ((mididispatch_t*)user_data)
          ->add_cc_triggeraction(argv[0]->i, argv[1]->i, &(argv[2]->s),
                                 argv[3]->i, argv[4]->i, "");
    return 0;
  }
  void add_note_triggeraction(uint8_t channel, uint8_t param,
                              const std::string& path, float min, float max,
                              const std::string& xpar);
  static int osc_note_triggeraction(const char*, const char*, lo_arg** argv,
                                    int argc, lo_message, void* user_data)
  {
    if(argc == 6)
      ((mididispatch_t*)user_data)
          ->add_note_triggeraction(argv[0]->i, argv[1]->i, &(argv[2]->s),
                                   argv[3]->i, argv[4]->i, &(argv[5]->s));
    if(argc == 5)
      ((mididispatch_t*)user_data)
          ->add_note_triggeraction(argv[0]->i, argv[1]->i, &(argv[2]->s),
                                   argv[3]->i, argv[4]->i, "");
    return 0;
  }
  void remove_cc_action(uint8_t channel, uint8_t param);
  void remove_all_cc_action();
  static int osc_cc_remove(const char*, const char*, lo_arg** argv, int argc,
                           lo_message, void* user_data)
  {
    if(argc == 2)
      ((mididispatch_t*)user_data)->remove_cc_action(argv[0]->i, argv[1]->i);
    else
      ((mididispatch_t*)user_data)->remove_all_cc_action();
    return 0;
  }
  void remove_note_action(uint8_t channel, uint8_t param);
  void remove_all_note_action();
  static int osc_note_remove(const char*, const char*, lo_arg** argv, int argc,
                             lo_message, void* user_data)
  {
    if(argc == 2)
      ((mididispatch_t*)user_data)->remove_note_action(argv[0]->i, argv[1]->i);
    else
      ((mididispatch_t*)user_data)->remove_all_note_action();
    return 0;
  }
  // Launchpad trigger scripts:
  void add_lp_script(uint8_t event, float min, float max, uint16_t val_off,
                     uint16_t val_on, const std::string& param_on,
                     const std::string& param_off);
  static int osc_add_lp_script(const char*, const char*, lo_arg** argv,
                               int argc, lo_message, void* user_data)
  {
    // trigger script:
    if(argc == 6)
      ((mididispatch_t*)user_data)
          ->add_lp_script(argv[0]->i, argv[1]->f, argv[2]->f, argv[3]->i,
                          argv[4]->i, &(argv[5]->s), "");
    if(argc == 4)
      ((mididispatch_t*)user_data)
          ->add_lp_script(argv[0]->i, 1, 127, argv[1]->i, argv[2]->i,
                          &(argv[3]->s), "");
    // toggle script:
    if(argc == 7)
      ((mididispatch_t*)user_data)
          ->add_lp_script(argv[0]->i, argv[1]->f, argv[2]->f, argv[3]->i,
                          argv[4]->i, &(argv[5]->s), &(argv[6]->s));
    if(argc == 5)
      ((mididispatch_t*)user_data)
          ->add_lp_script(argv[0]->i, 1, 127, argv[1]->i, argv[2]->i,
                          &(argv[3]->s), &(argv[4]->s));
    return 0;
  }
  void remove_lp_script(uint8_t event);
  static int osc_remove_lp_script(const char*, const char*, lo_arg** argv,
                                  int argc, lo_message, void* user_data)
  {
    if(argc == 1)
      ((mididispatch_t*)user_data)->remove_lp_script(argv[0]->i);
    return 0;
  }
  void select_lp_script(const std::string& param);
  static int osc_select_lp_script(const char*, const char*, lo_arg** argv,
                                  int argc, lo_message, void* user_data)
  {
    if(argc == 1)
      ((mididispatch_t*)user_data)->select_lp_script(&(argv[0]->s));
    return 0;
  }
  void select_lp_script(uint8_t event, bool run, int midival);
  void clear_lp_script();
  static int osc_clear_lp_script(const char*, const char*, lo_arg**, int argc,
                                 lo_message, void* user_data)
  {
    if(argc == 0)
      ((mididispatch_t*)user_data)->clear_lp_script();
    return 0;
  }

private:
  std::vector<std::pair<uint16_t, m_msg_t>> ccmsg;
  std::vector<std::pair<uint16_t, m_msg_t>> notemsg;
  std::vector<std::pair<uint16_t, m_msg_t>> mmcmsg;
  std::mutex mtxdispatch;
  lo_address copytarget = NULL;
  std::map<uint8_t, lp_script_t> lp_scriptmap;
  std::mutex mtxlp_scriptmap;
};

void mididispatch_t::validate_attributes(std::string& msg) const
{
  TASCAR::xml_element_t::validate_attributes(msg);
  for(auto sne : tsccfg::node_get_children(e, "ccmsg")) {
    TASCAR::xml_element_t xml(sne);
    xml.validate_attributes(msg);
  }
  for(auto sne : tsccfg::node_get_children(e, "notemsg")) {
    TASCAR::xml_element_t xml(sne);
    xml.validate_attributes(msg);
  }
  for(auto sne : tsccfg::node_get_children(e, "mmcmsg")) {
    TASCAR::xml_element_t xml(sne);
    xml.validate_attributes(msg);
  }
}

mididispatch_t::mididispatch_t(const TASCAR::module_cfg_t& cfg)
    : mididispatch_vars_t(cfg), TASCAR::midi_ctl_t(name)
{
  for(auto sne : tsccfg::node_get_children(e, "ccmsg")) {
    m_msg_t action;
    TASCAR::xml_element_t xml(sne);
    action.parse(xml);
    uint32_t channel = 0;
    uint32_t param = 0;
    xml.GET_ATTRIBUTE(channel, "", "MIDI channel");
    xml.GET_ATTRIBUTE(param, "", "MIDI CC parameter");
    ccmsg.push_back(
        std::pair<uint16_t, m_msg_t>(256 * channel + param, action));
  }
  for(auto sne : tsccfg::node_get_children(e, "notemsg")) {
    m_msg_t action;
    TASCAR::xml_element_t xml(sne);
    action.parse(xml);
    uint32_t channel = 0;
    uint32_t note = 0;
    xml.GET_ATTRIBUTE(channel, "", "MIDI channel");
    xml.GET_ATTRIBUTE(note, "", "MIDI note");
    notemsg.push_back(
        std::pair<uint16_t, m_msg_t>(256 * channel + note, action));
  }
  for(auto sne : tsccfg::node_get_children(e, "mmcmsg")) {
    m_msg_t action;
    TASCAR::xml_element_t xml(sne);
    action.parse(xml);
    uint32_t deviceid = 127;
    uint32_t command = 1;
    xml.GET_ATTRIBUTE(deviceid, "", "MMC device ID");
    xml.GET_ATTRIBUTE(command, "", "MMC command");
    mmcmsg.push_back(
        std::pair<uint16_t, m_msg_t>(256 * deviceid + command, action));
  }
  parse_xml_connections(e);
  std::string initsysex;
  GET_ATTRIBUTE(initsysex, "",
                "SysEx message (hex mode) sent at initialization");
  if(!initsysex.empty()) {
    auto sysex = hex_string2bytes(initsysex);
    send_midi_sysex(sysex.size(), sysex.data());
  }
  if(!copyurl.empty())
    copytarget = lo_address_new_from_url(copyurl.c_str());
  add_variables(session);
}

void mididispatch_t::add_variables(TASCAR::osc_server_t* srv)
{
  srv->set_variable_owner(
      TASCAR::strrep(TASCAR::tscbasename(__FILE__), ".cc", ""));
  std::string prefix_(srv->get_prefix());
  srv->set_prefix(std::string("/") + name);
  srv->add_method("/send/cc", "iii", &mididispatch_t::osc_sendcc, this);
  srv->add_method("/send/note", "iii", &mididispatch_t::osc_sendnote, this);
  srv->add_method("/add/cc/float", "iisffs",
                  &mididispatch_t::osc_cc_floataction, this);
  srv->add_method("/add/cc/float", "iisff", &mididispatch_t::osc_cc_floataction,
                  this);
  srv->add_method("/add/cc/trigger", "iisiis",
                  &mididispatch_t::osc_cc_triggeraction, this, "",
                  "channel param path min max msgarg");
  srv->add_method("/add/cc/trigger", "iisii",
                  &mididispatch_t::osc_cc_triggeraction, this, "",
                  "channel param path min max");
  srv->add_method("/del/cc", "ii", &mididispatch_t::osc_cc_remove, this);
  srv->add_method("/del/cc/all", "", &mididispatch_t::osc_cc_remove, this);
  srv->add_method("/add/note/float", "iisffs",
                  &mididispatch_t::osc_note_floataction, this);
  srv->add_method("/add/note/float", "iisff",
                  &mididispatch_t::osc_note_floataction, this);
  srv->add_method("/add/note/trigger", "iisiis",
                  &mididispatch_t::osc_note_triggeraction, this);
  srv->add_method("/add/note/trigger", "iisii",
                  &mididispatch_t::osc_note_triggeraction, this);
  srv->add_method("/del/note", "ii", &mididispatch_t::osc_note_remove, this);
  srv->add_method("/del/note/all", "", &mididispatch_t::osc_note_remove, this);
  if(oscinput) {
    srv->add_method("/rec/note", "iii", &mididispatch_t::osc_rec_note, this);
    srv->add_method("/rec/cc", "iii", &mididispatch_t::osc_rec_cc, this);
  }
  srv->add_method("/add/lpscript", "iffiis", &mididispatch_t::osc_add_lp_script,
                  this, true, false, "", "event min max valoff valon script");
  srv->add_method("/add/lpscript", "iiis", &mididispatch_t::osc_add_lp_script,
                  this, true, false, "", "event valoff valon script");
  srv->add_method("/add/lpscript", "iffiiss",
                  &mididispatch_t::osc_add_lp_script, this, true, false, "",
                  "event min max valoff valon scripton scriptoff");
  srv->add_method("/add/lpscript", "iiis", &mididispatch_t::osc_add_lp_script,
                  this, true, false, "", "event valoff valon script");
  srv->add_method("/add/lpscript", "iiiss", &mididispatch_t::osc_add_lp_script,
                  this, true, false, "",
                  "event valoff valon scripton scriptoff");
  srv->add_method("/del/lpscript", "i", &mididispatch_t::osc_remove_lp_script,
                  this);
  srv->add_method("/select/lpscript", "s",
                  &mididispatch_t::osc_select_lp_script, this);
  srv->add_method("/clear/lpscript", "", &mididispatch_t::osc_clear_lp_script,
                  this);
  srv->set_prefix(prefix_);
  srv->unset_variable_owner();
}

void mididispatch_t::add_lp_script(uint8_t event, float min, float max,
                                   uint16_t val_off, uint16_t val_on,
                                   const std::string& param_on,
                                   const std::string& param_off)
{
  lp_script_t lp_script;
  lp_script.min = min;
  lp_script.max = max;
  lp_script.val_on = val_on;
  lp_script.val_off = val_off;
  lp_script.param_on = param_on;
  lp_script.param_off = param_off;
  lp_script.is_toggle = !param_off.empty();
  lp_script.msg_on.set_triggeraction("/runscript", min, max);
  lp_script.msg_on.append_data(param_on);
  if(lp_script.is_toggle) {
    lp_script.msg_off.set_triggeraction("/runscript", min, max);
    lp_script.msg_off.append_data(param_off);
  }
  {
    std::lock_guard<std::mutex> lock(mtxlp_scriptmap);
    lp_scriptmap[event] = lp_script;
  }
  uint8_t x = (event / 10);
  uint8_t y = (event % 10);
  bool iscc = (x > 8) || (y > 8);
  uint16_t val = val_off;
  int16_t ch = val / 500;
  val = val % 500;
  if(iscc) {
    remove_cc_action(0, event);
    // add_cc_triggeraction(0, event, "/runscript", min, max, param);
    send_midi_(ch, event, val);
  } else {
    remove_note_action(0, event);
    // add_note_triggeraction(0, event, "/runscript", min, max, param);
    send_midi_note_(ch, event, val);
  }
}

void mididispatch_t::remove_lp_script(uint8_t event)
{
  {
    std::lock_guard<std::mutex> lock(mtxlp_scriptmap);
    auto idx = lp_scriptmap.find(event);
    if(idx != lp_scriptmap.end())
      lp_scriptmap.erase(idx);
  }
  uint8_t x = (event / 10);
  uint8_t y = (event % 10);
  bool iscc = (x > 8) || (y > 8);
  if(iscc) {
    remove_cc_action(0, event);
    send_midi_(0, event, 0);
  } else {
    remove_note_action(0, event);
    send_midi_note_(0, event, 0);
  }
}

void mididispatch_t::select_lp_script(uint8_t event, bool run, int midival)
{
  std::lock_guard<std::mutex> lock(mtxlp_scriptmap);
  for(auto& lp_script : lp_scriptmap) {
    uint8_t x = (lp_script.first / 10);
    uint8_t y = (lp_script.first % 10);
    bool iscc = (x > 8) || (y > 8);
    if(lp_script.second.is_toggle) {
      if(lp_script.first == event) {
        if(((float)midival >= lp_script.second.min) &&
           ((float)midival <= lp_script.second.max)) {
          uint16_t val = 0;
          if(lp_script.second.state) {
            // going to "off" state:
            lp_script.second.state = false;
            val = lp_script.second.val_off;
            if(run) {
              std::lock_guard<std::mutex> lock(mtxdispatch);
              lp_script.second.msg_off.updatemsg(session, midival);
            }
          } else {
            // going to "on" state:
            lp_script.second.state = true;
            val = lp_script.second.val_on;
            if(run) {
              std::lock_guard<std::mutex> lock(mtxdispatch);
              lp_script.second.msg_on.updatemsg(session, midival);
            }
          }
          int16_t ch = val / 500;
          val = val % 500;
          if(iscc)
            send_midi_(ch, lp_script.first, val);
          else
            send_midi_note_(ch, lp_script.first, val);
        }
      }
    } else {
      uint16_t val = lp_script.second.val_off;
      if(lp_script.first == event) {
        val = lp_script.second.val_on;
        if(run) {
          lp_script.second.msg_on.updatemsg(session, midival);
        }
      }
      int16_t ch = val / 500;
      val = val % 500;
      if(iscc)
        send_midi_(ch, lp_script.first, val);
      else
        send_midi_note_(ch, lp_script.first, val);
    }
  }
}

void mididispatch_t::select_lp_script(const std::string& param)
{
  std::lock_guard<std::mutex> lock(mtxlp_scriptmap);
  for(auto& lp_script : lp_scriptmap) {
    uint8_t x = (lp_script.first / 10);
    uint8_t y = (lp_script.first % 10);
    bool iscc = (x > 8) || (y > 8);
    uint16_t val = lp_script.second.val_off;
    if(lp_script.second.param_on == param)
      val = lp_script.second.val_on;
    else if(lp_script.second.param_off == param)
      val = lp_script.second.val_off;
    int16_t ch = val / 500;
    val = val % 500;
    if(iscc)
      send_midi_(ch, lp_script.first, val);
    else
      send_midi_note_(ch, lp_script.first, val);
  }
}

void mididispatch_t::clear_lp_script()
{
  for(uint8_t x = 1; x < 10; ++x)
    for(uint8_t y = 1; y < 10; ++y) {
      uint8_t event = 10 * x + y;
      bool iscc = (x > 8) || (y > 8);
      if(iscc) {
        send_midi_(0, event, 0);
        remove_cc_action(0, event);
      } else {
        send_midi_note_(0, event, 0);
        remove_note_action(0, event);
      }
    }
  {
    std::lock_guard<std::mutex> lock(mtxlp_scriptmap);
    lp_scriptmap.clear();
  }
}

void mididispatch_t::remove_cc_action(uint8_t channel, uint8_t param)
{
  for(auto it = ccmsg.begin(); it != ccmsg.end();) {
    if(it->first == 256 * channel + param)
      it = ccmsg.erase(it);
    else
      ++it;
  }
}

void mididispatch_t::remove_all_cc_action()
{
  ccmsg.clear();
}

void mididispatch_t::add_cc_floataction(uint8_t channel, uint8_t param,
                                        const std::string& path, float min,
                                        float max, const std::string& xpar)
{
  m_msg_t action;
  action.set_floataction(path, min, max);
  action.append_data(xpar);
  ccmsg.push_back(std::pair<uint16_t, m_msg_t>(256 * channel + param, action));
}

void mididispatch_t::add_cc_triggeraction(uint8_t channel, uint8_t param,
                                          const std::string& path, float min,
                                          float max, const std::string& xpar)
{
  m_msg_t action;
  action.set_triggeraction(path, min, max);
  action.append_data(xpar);
  ccmsg.push_back(std::pair<uint16_t, m_msg_t>(256 * channel + param, action));
}

void mididispatch_t::remove_note_action(uint8_t channel, uint8_t param)
{
  for(auto it = notemsg.begin(); it != notemsg.end();) {
    if(it->first == 256 * channel + param)
      it = notemsg.erase(it);
    else
      ++it;
  }
}

void mididispatch_t::remove_all_note_action()
{
  notemsg.clear();
}

void mididispatch_t::add_note_floataction(uint8_t channel, uint8_t param,
                                          const std::string& path, float min,
                                          float max, const std::string& xpar)
{
  m_msg_t action;
  action.set_floataction(path, min, max);
  action.append_data(xpar);
  notemsg.push_back(
      std::pair<uint16_t, m_msg_t>(256 * channel + param, action));
}

void mididispatch_t::add_note_triggeraction(uint8_t channel, uint8_t param,
                                            const std::string& path, float min,
                                            float max, const std::string& xpar)
{
  m_msg_t action;
  action.set_triggeraction(path, min, max);
  action.append_data(xpar);
  notemsg.push_back(
      std::pair<uint16_t, m_msg_t>(256 * channel + param, action));
}

void mididispatch_t::configure()
{
  start_service();
}

void mididispatch_t::release()
{
  stop_service();
  TASCAR::module_base_t::release();
}

mididispatch_t::~mididispatch_t()
{
  if(copytarget)
    lo_address_free(copytarget);
}

void mididispatch_t::emit_event(int channel, int param, int value)
{
  uint16_t ctl(256 * channel + param);
  bool known = false;
  for(auto& m : ccmsg)
    if(m.first == ctl) {
      std::lock_guard<std::mutex> lock(mtxdispatch);
      m.second.updatemsg(session, value);
      known = true;
    }
  if((channel == 0) && (lp_scriptmap.size() > 0))
    select_lp_script(param, true, value);
  if((!known) && dumpmsg) {
    char ctmp[256];
    snprintf(ctmp, 256, "%d/%d: %d", channel, param, value);
    ctmp[255] = 0;
    std::cout << ctmp << std::endl;
  }
}

void mididispatch_t::emit_event_note(int channel, int pitch, int velocity)
{
  uint16_t ctl(256 * channel + pitch);
  bool known = false;
  for(auto& m : notemsg)
    if(m.first == ctl) {
      std::lock_guard<std::mutex> lock(mtxdispatch);
      m.second.updatemsg(session, velocity);
      known = true;
    }
  if((channel == 0) && (lp_scriptmap.size() > 0))
    select_lp_script(pitch, true, velocity);
  if((!known) && dumpmsg) {
    char ctmp[256];
    snprintf(ctmp, 256, "Note %d/%d: %d", channel, pitch, velocity);
    ctmp[255] = 0;
    std::cout << ctmp << std::endl;
  }
}

void mididispatch_t::emit_event_mmc(uint8_t deviceid, uint8_t cmd)
{
  // uint16_t ctl(channel + param);
  bool known = false;
  for(auto& m : mmcmsg) {
    bool same_device = ((m.first >> 8) == deviceid);
    bool any_device = (((m.first >> 8) == 127) || (deviceid == 127));
    if((same_device || any_device) && ((m.first & 0xff) == cmd)) {
      std::lock_guard<std::mutex> lock(mtxdispatch);
      m.second.updatemsg(session, 0);
      known = true;
    }
  }
  if((!known) && dumpmsg) {
    char ctmp[256];
    snprintf(ctmp, 256, "MMC device-ID %02x command %02x", deviceid, cmd);
    ctmp[255] = 0;
    std::cout << ctmp << std::endl;
  }
}

REGISTER_MODULE(mididispatch_t);

/*
 * Local Variables:
 * mode: c++
 * c-basic-offset: 2
 * indent-tabs-mode: nil
 * compile-command: "make -C .."
 * End:
 */
