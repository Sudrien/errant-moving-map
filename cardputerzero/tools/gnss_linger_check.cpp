#include <csignal>
// gnss_linger_check -- gnss_linger (src/platform/gnss_receiver.cpp): the
// Cap left on after the map, taken over by the next, switched off when
// the time runs out or the waiting process is stopped. On a pty and a
// plain file standing in for the port and the power switch. `ctest`.
//
// SPDX-License-Identifier: MIT
#include "gnss_receiver.h"
#include <string>
#include <cstdio>
#include <fstream>
#include <pty.h>
#include <unistd.h>
#include <thread>
#include <chrono>
using namespace std::chrono_literals;
static int rd(const char*p){std::ifstream i(p);int v=-9;i>>v;return v;}
static void wr(const char*p,int v){std::ofstream o(p);o<<v<<"\n";}
int fails=0;
#define CHECK(c,m) do{if(!(c)){++fails;printf("FAIL %s\n",m);}else printf("ok %s\n",m);}while(0)
int main(int argc,char**argv){
  const std::string dir=argc>1?argv[1]:"/tmp";
  const std::string pws=dir+"/linger_power", pids=dir+"/linger.pid";
  int m,s; char name[64]; openpty(&m,&s,name,nullptr,nullptr);
  const char*pw=pws.c_str(), *pid=pids.c_str(); unlink(pid);
  wr(pw,0);
  platform::GnssOpenStatus st; std::string err;
  { auto r=platform::GnssReceiver::open(name,115200,pw,st,err,{2,pid});
    CHECK(r && rd(pw)==1,"switched on"); }
  CHECK(rd(pw)==1,"still on after the map");
  CHECK(access(pid,F_OK)==0,"pid file");
  { auto r=platform::GnssReceiver::open(name,115200,pw,st,err,{2,pid});
    CHECK(r && r->power_note()=="still on","taken over");
    CHECK(access(pid,F_OK)!=0,"pid file gone");
    std::this_thread::sleep_for(2500ms);
    CHECK(rd(pw)==1,"cancelled: not switched off under the new map"); }
  std::this_thread::sleep_for(2500ms);
  CHECK(rd(pw)==0,"off after the linger");
  // SIGTERM: off at once
  { auto r=platform::GnssReceiver::open(name,115200,pw,st,err,{30,pid}); }
  int p=rd(pid); kill(p,SIGTERM); std::this_thread::sleep_for(300ms);
  CHECK(rd(pw)==0,"SIGTERM: off at once");
  // already on by someone else: left on, no linger
  unlink(pid); wr(pw,1);
  { auto r=platform::GnssReceiver::open(name,115200,pw,st,err,{2,pid}); CHECK(r->power_note()=="already on","already on"); }
  CHECK(access(pid,F_OK)!=0 && rd(pw)==1,"someone else's: left on, no linger");
  // linger 0
  wr(pw,0);
  { auto r=platform::GnssReceiver::open(name,115200,pw,st,err,{0,pid}); }
  CHECK(rd(pw)==0,"linger 0: off at once");
  printf("gnss_linger_check: %d failures\n",fails); return fails;
}
