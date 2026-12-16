/**
 * @file   pdfexport.h
 * @author Giso Grimm
 * @ingroup GUI
 * @brief  PDF export class
 */
/* License (GPL)
 *
 * Copyright (C) 2018  Giso Grimm
 *
 * This program is free software; you can redistribute it and/ or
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
#ifndef PDFEXPORT_H
#define PDFEXPORT_H

#include "gui_elements.h"

namespace TASCAR {

  /// Export TASCAR scene to PDF
  class pdfexport_t {
  public:
    pdfexport_t(TASCAR::session_t* s, const std::string& fname, bool acmodel);

  private:
    void draw(TSCGUI::scene_draw_t::viewt_t persp);
    void draw_views(TASCAR::scene_render_rt_t* s);
    TSCGUI::scene_draw_t drawer;
    std::string filename;
    double height;
    double width;
    double lmargin;
    double rmargin;
    double tmargin;
    double bmargin;
    Cairo::RefPtr<Cairo::PdfSurface> surface;
  };

  std::string
  export_svg(TASCAR::session_t* s, double width_in_points,
             double height_in_points,
             TSCGUI::scene_draw_t::viewt_t persp = TSCGUI::scene_draw_t::xy);

  std::string
  export_svg(TASCAR::render_core_t* s, double width_in_points,
             double height_in_points,
             TSCGUI::scene_draw_t::viewt_t persp = TSCGUI::scene_draw_t::xy);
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
