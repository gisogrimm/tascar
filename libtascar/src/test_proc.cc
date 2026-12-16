/*
 * This file is part of TASCAR.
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

#include <unistd.h>
#include <stdio.h>

void touch(const char* fname)
{
  FILE* fh = fopen(fname,"w");
  if( fh )
    fclose(fh);
  else
    fprintf(stderr,"Unable to create file \"%s\".\n",fname);
}


int main(int argc,char** argv)
{
  char s_start[1024];
  s_start[1023] = 0;
  snprintf(s_start, 1023, "test_proc%s_started", (argc>1)?(argv[1]):(""));
  char s_end[1024];
  s_end[1023] = 0;
  snprintf(s_end, 1023, "test_proc%s_ended", (argc>1)?(argv[1]):(""));
  remove(s_start);
  remove(s_end);
  touch(s_start);
  sleep(3);
  touch(s_end);
  return 0;
}

// Local Variables:
// compile-command: "make -C ../ testbin"
// End:
