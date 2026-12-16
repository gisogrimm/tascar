/*
 * This file is part of the TASCAR software, see <http://tascar.org/>
 *
 * Copyright (c) 2021 Hörzentrum Oldenburg
 * Copyright (c) 2024 Giso Grimm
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

#include <gtest/gtest.h>

#include "tascar_os.h"

#include <stdio.h>
#include <unistd.h>

TEST(tascar_os, strptime)
{
  struct tm time = {}, time0 = {};
  EXPECT_EQ(nullptr, TASCAR::strptime("2020-02-29 12:34:error",
                                      "%Y-%m-%d %H:%M:%S", &time));
  time = time0;
  EXPECT_EQ('\0', *TASCAR::strptime("2020-02-29 12:34:56", "%Y-%m-%d %H:%M:%S",
                                    &time));
  EXPECT_EQ(2020 - 1900, time.tm_year);
  EXPECT_EQ(2 - 1, time.tm_mon);
  EXPECT_EQ(29, time.tm_mday);
  EXPECT_EQ(12, time.tm_hour);
  EXPECT_EQ(34, time.tm_min);
  EXPECT_EQ(56, time.tm_sec);

  EXPECT_EQ(nullptr, TASCAR::strptime("2020-02-error", "%Y-%m-%d", &time));
  time = time0;
  EXPECT_EQ(' ',
            *TASCAR::strptime("2020-02-29 12:34:error", "%Y-%m-%d", &time));
  EXPECT_EQ(2020 - 1900, time.tm_year);
  EXPECT_EQ(2 - 1, time.tm_mon);
  EXPECT_EQ(29, time.tm_mday);
  EXPECT_EQ(0, time.tm_hour);
  EXPECT_EQ(0, time.tm_min);
  EXPECT_EQ(0, time.tm_sec);

  EXPECT_EQ(nullptr,
            TASCAR::strptime("2020-02-29T12:34:error", "%Y-%m-%dT%T", &time));
  time = time0;
  EXPECT_EQ(',',
            *TASCAR::strptime("2020-02-29T12:34:56,", "%Y-%m-%dT%T", &time));
  EXPECT_EQ(2020 - 1900, time.tm_year);
  EXPECT_EQ(2 - 1, time.tm_mon);
  EXPECT_EQ(29, time.tm_mday);
  EXPECT_EQ(12, time.tm_hour);
  EXPECT_EQ(34, time.tm_min);
  EXPECT_EQ(56, time.tm_sec);
}

TEST(tascar_os, dynamic_lib_extension)
{
#ifdef _WIN32
  EXPECT_STREQ(".dll", TASCAR::dynamic_lib_extension());
#elif defined(__APPLE__)
  EXPECT_STREQ(".dylib", TASCAR::dynamic_lib_extension());
#else
  EXPECT_STREQ(".so", TASCAR::dynamic_lib_extension());
#endif
}

TEST(tascar_os, fnmatch)
{
  // trivial single-asterisk pattern matches simple names in both modes
  EXPECT_EQ(0, TASCAR::fnmatch("*", "name", 0));
  EXPECT_EQ(0, TASCAR::fnmatch("*", "name", true));

  // trivial single-asterisk pattern matches paths only in one mode
  EXPECT_EQ(0, TASCAR::fnmatch("*", "/name", 0));
  EXPECT_NE(0, TASCAR::fnmatch("*", "/name", true));

  // typical usage has a single asterisk as one dir component
  EXPECT_EQ(0, TASCAR::fnmatch("/*/receiver", "/scene/receiver", 0));
  EXPECT_NE(0, TASCAR::fnmatch("/*/receiver", "/scene/sender", 0));
  EXPECT_EQ(0, TASCAR::fnmatch("/*/receiver", "/scene/receiver", true));
  EXPECT_NE(0, TASCAR::fnmatch("/*/receiver", "/scene/sender", true));

  // matching (or not) forward slashes with asterisk in non-trivial pattern
  EXPECT_EQ(0, TASCAR::fnmatch("*/receiver", "/scene/receiver", 0));
  EXPECT_NE(0, TASCAR::fnmatch("*/receiver", "/scene/receiver", true));

  // Test cases inspired by use cases in other TASCAR tests
  EXPECT_EQ(0, TASCAR::fnmatch("", "", true));
  EXPECT_EQ(0, TASCAR::fnmatch("", "", 0));
  EXPECT_NE(0, TASCAR::fnmatch("", "out", true));
  EXPECT_NE(0, TASCAR::fnmatch("", "out", 0));
  EXPECT_NE(0, TASCAR::fnmatch("", "1", true));
  EXPECT_NE(0, TASCAR::fnmatch("", "1", 0));
  EXPECT_EQ(0, TASCAR::fnmatch("out", "out", true));
  EXPECT_EQ(0, TASCAR::fnmatch("out", "out", 0));
  EXPECT_NE(0, TASCAR::fnmatch("out", "wall", true));
  EXPECT_NE(0, TASCAR::fnmatch("out", "wall", 0));
}

#include <limits.h>

TEST(tascar_os, realpath)
{
  char buf[PATH_MAX * 2];

  // realpath should be able to resolve "."
  EXPECT_EQ(buf, TASCAR::realpath(".", buf));

  // and should resolve it to the current working directory.
  char cwd[PATH_MAX * 2];
  auto no_ignored_return_value_warning = getcwd(cwd, PATH_MAX * 2);
  cwd[PATH_MAX * 2 - 1] = 0;
  EXPECT_STREQ(cwd, buf);
  (void)no_ignored_return_value_warning;

#ifdef _WIN32
  // On Windows, the realpath will either start with two backslashes,
  // or with driveletter-colon-backslash
  EXPECT_TRUE(
      (buf[0] == '\\' && buf[1] == '\\') ||
      (buf[0] >= 'A' && buf[0] <= 'Z' && buf[1] == ':' && buf[2] == '\\'));
#else
  // On Unix, the realpath will start with a slash
  EXPECT_EQ('/', buf[0]);
#endif
}

bool tascarfexists(const char* fname)
{
  FILE* fh = fopen(fname, "r");
  if(fh) {
    fclose(fh);
    return true;
  }
  return false;
}

TEST(tascar_os, system)
{
  pid_t pid = -1;
  pid = TASCAR::system("./build/test_proc", false);
  EXPECT_TRUE((pid != -1));
  sleep(1);
  EXPECT_TRUE(tascarfexists("test_proc_started"));
  EXPECT_FALSE(tascarfexists("test_proc_ended"));
  sleep(4);
  EXPECT_TRUE(tascarfexists("test_proc_ended"));
}

TEST(tascar_os, terminateprocess)
{
  pid_t pid = -1;
  pid = TASCAR::system("./build/test_proc", false);
  EXPECT_TRUE((pid != -1));
  sleep(1);
  TASCAR::terminate_process(pid);
  EXPECT_TRUE(tascarfexists("test_proc_started"));
  EXPECT_FALSE(tascarfexists("test_proc_ended"));
  sleep(4);
  EXPECT_FALSE(tascarfexists("test_proc_ended"));
}

TEST(tascar_os, system2)
{
  pid_t pid1 = -1;
  pid_t pid2 = -1;
  pid1 = TASCAR::system("./build/test_proc _1", false);
  EXPECT_TRUE((pid1 != -1));
  pid2 = TASCAR::system("./build/test_proc _2", false);
  EXPECT_TRUE((pid2 != -1));
  EXPECT_NE(pid1, pid2);
  sleep(1);
  TASCAR::terminate_process(pid1);
  TASCAR::terminate_process(pid2);
  EXPECT_TRUE(tascarfexists("test_proc_1_started"));
  EXPECT_FALSE(tascarfexists("test_proc_1_ended"));
  EXPECT_TRUE(tascarfexists("test_proc_2_started"));
  EXPECT_FALSE(tascarfexists("test_proc_2_ended"));
  sleep(4);
  EXPECT_FALSE(tascarfexists("test_proc_1_ended"));
  EXPECT_FALSE(tascarfexists("test_proc_2_ended"));
}

TEST(tascar_os, systemshell)
{
  pid_t pid = -1;
  pid = TASCAR::system("./build/test_proc _shell", true);
  EXPECT_TRUE((pid != -1));
  sleep(1);
  EXPECT_TRUE(tascarfexists("test_proc_shell_started"));
  EXPECT_FALSE(tascarfexists("test_proc_shell_ended"));
  sleep(4);
  EXPECT_TRUE(tascarfexists("test_proc_shell_ended"));
}

// Local Variables:
// compile-command: "make -C ../.. unit-tests"
// coding: utf-8-unix
// c-basic-offset: 2
// indent-tabs-mode: nil
// End:
