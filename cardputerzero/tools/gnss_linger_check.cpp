// gnss_linger_check -- gnss_linger (src/platform/gnss_receiver.cpp): the
// Cap left on after the map, taken over by the next, switched off when
// the time runs out or the waiting process is stopped. On a pty and a
// plain file standing in for the port and the power switch. `ctest`.
//
// SPDX-License-Identifier: MIT
#include "gnss_receiver.h"
#include <csignal>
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
  setvbuf(stdout,nullptr,_IONBF,0);   // every line out, whatever happens next
  int m,s; char name[64];
  if(openpty(&m,&s,name,nullptr,nullptr)!=0){printf("skipped: no pty\n");return 77;}
  const char*pw=pws.c_str(), *pid=pids.c_str(); unlink(pid);
  wr(pw,0);
  platform::GnssOpenStatus st; std::string err;
  // A receiver that would not open says why, and the checks after it fail
  // rather than crash.
  auto open_it=[&](int secs){auto r=platform::GnssReceiver::open(name,115200,pw,st,err,{secs,pid});
    if(!r)printf("  open: %s (%s)\n",platform::describe(st),err.c_str()); return r;};
  { auto r=open_it(2);
    CHECK(r && rd(pw)==1,"switched on"); }
  CHECK(rd(pw)==1,"still on after the map");
  CHECK(access(pid,F_OK)==0,"pid file");
  { auto r=open_it(2);
    CHECK(r && r->power_note()=="still on","taken over");
    CHECK(access(pid,F_OK)!=0,"pid file gone");
    std::this_thread::sleep_for(2500ms);
    CHECK(rd(pw)==1,"cancelled: not switched off under the new map"); }
  std::this_thread::sleep_for(2500ms);
  CHECK(rd(pw)==0,"off after the linger");
  // SIGTERM: off at once
  { auto r=open_it(30); }
  // Only a real pid: kill() of 0 or a negative number is a process group.
  int p=rd(pid); if(p>1) kill(p,SIGTERM); std::this_thread::sleep_for(300ms);
  CHECK(rd(pw)==0,"SIGTERM: off at once");
  // already on by someone else: left on, no linger
  unlink(pid); wr(pw,1);
  { auto r=open_it(2); CHECK(r && r->power_note()=="already on","already on"); }
  CHECK(access(pid,F_OK)!=0 && rd(pw)==1,"someone else's: left on, no linger");
  // linger 0
  wr(pw,0);
  { auto r=open_it(0); }
  CHECK(rd(pw)==0,"linger 0: off at once");
  // Opened again in the same process, as the map's 10 s retry does: the
  // exclusive mode given back on close (TIOCNXCL), or not root fails here.
  { auto r=open_it(0); CHECK(r!=nullptr,"opened again after a close"); }
  printf("gnss_linger_check: %d failures\n",fails); return fails;
}
