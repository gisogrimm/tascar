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
#ifndef LICENSEHANDLER_H
#define LICENSEHANDLER_H

//#include <libxml++/libxml++.h>
#include "tscconfig.h"
#include <string>
#include <map>
#include <set>

class licensehandler_t {
public:
  void add_license( const std::string& license, const std::string& attribution, const std::string& tag );
  void add_author( const std::string& author, const std::string& tag );
  void add_bibliography( const std::vector<std::string>& bib );
  void add_bibitem( const std::string& bib );
  bool has_authors() const;
  std::string get_authors() const;
  std::string legal_stuff(bool use_markup = false) const;
  std::string show_unknown() const;
  bool distributable() const;
  licensehandler_t();
private:
  std::map<std::string,std::set<std::string> > authors;
  std::map<std::string,std::set<std::string> > licenses;
  std::map<std::string,std::set<std::string> > attributions;
  std::map<std::string,std::string> licensedcomponents;
  std::vector<std::string> bibliography;
};

class licensed_component_t {
public:
  licensed_component_t(const std::string&);
  ~licensed_component_t();
  virtual void add_licenses( licensehandler_t* );
private:
  std::string type;
  bool license_added;
};

void get_license_info( tsccfg::node_t e, const std::string& fname, std::string& license, std::string& attribution );

#endif

/*
 * Local Variables:
 * mode: c++
 * c-basic-offset: 2
 * indent-tabs-mode: nil
 * compile-command: "make -C .."
 * End:
 */
