// Test-only local XSMP server. Never installed or run on a live desktop.
#include <X11/SM/SMlib.h>
#include <X11/ICE/ICElib.h>
#include <poll.h>
#include <unistd.h>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
static SmsConn client=nullptr;
static bool saved=false;
static Bool auth(char *) {return True;}
static void ice_error(IceConn) {}
static Status reg(SmsConn c,SmPointer,char *old){free(old);char *id=SmsGenerateClientID(c);if(!id)return False;auto ok=SmsRegisterClientReply(c,id);free(id);client=c;std::cout<<"REGISTERED"<<std::endl;return ok;}
static void save_done(SmsConn,SmPointer,Bool success){saved=success;std::cout<<(success?"SAVED":"SAVE_FAILED")<<std::endl;}
static void closed(SmsConn c,SmPointer,int count,char **reasons){SmFreeReasons(count,reasons);SmsCleanUp(c);client=nullptr;std::cout<<"CLOSED"<<std::endl;}
static void props(SmsConn,SmPointer,int n,SmProp **p){for(int i=0;i<n;++i){if(!strcmp(p[i]->name,SmRestartStyleHint)&&p[i]->num_vals==1&&p[i]->vals[0].length==1&&*static_cast<unsigned char*>(p[i]->vals[0].value)==SmRestartNever)std::cout<<"RESTART_NEVER"<<std::endl;SmFreeProperty(p[i]);}free(p);}
static Status new_client(SmsConn,SmPointer,unsigned long *mask,SmsCallbacks *cb,char **){*cb={};cb->register_client={reg,nullptr};cb->save_yourself_done={save_done,nullptr};cb->close_connection={closed,nullptr};cb->set_properties={props,nullptr};*mask=SmsRegisterClientProcMask|SmsSaveYourselfDoneProcMask|SmsCloseConnectionProcMask|SmsSetPropertiesProcMask;return True;}
int main(){char err[256]{};IceSetIOErrorHandler(ice_error);if(!SmsInitialize("test-only","1",new_client,nullptr,auth,sizeof(err),err)){std::cerr<<err;return 1;}int n=0;IceListenObj *listeners=nullptr;if(!IceListenForConnections(&n,&listeners,sizeof(err),err)){std::cerr<<err;return 1;}int use=-1;std::string addr;for(int i=0;i<n;++i){char *a=IceGetListenConnectionString(listeners[i]);std::string s=a?a:"";free(a);if(use<0&&(s.rfind("local/",0)==0||s.rfind("unix/",0)==0)){use=i;addr=s;}}if(use<0){std::cerr<<"no local ICE transport";return 1;}IceSetHostBasedAuthProc(listeners[use],auth);std::cout<<addr<<std::endl;IceConn ice=nullptr;while(true){pollfd fds[]={{STDIN_FILENO,POLLIN,0},{IceGetListenConnectionNumber(listeners[use]),POLLIN,0},{ice?IceConnectionNumber(ice):-1,POLLIN,0}};if(poll(fds,3,2000)<0)return 1;if(fds[1].revents&POLLIN){IceAcceptStatus st;ice=IceAcceptConnection(listeners[use],&st);if(!ice)return 2;IceSetShutdownNegotiation(ice,False);}if(fds[2].revents){auto r=IceProcessMessages(ice,nullptr,nullptr);if(r!=IceProcessMessagesSuccess){ice=nullptr;client=nullptr;}}if(fds[0].revents){std::string cmd;if(!std::getline(std::cin,cmd)||cmd=="quit")break;if(!client){std::cout<<"NO_CLIENT"<<std::endl;continue;}if(cmd=="save"){saved=false;SmsSaveYourself(client,SmSaveBoth,True,SmInteractStyleNone,False);}else if(cmd=="cancel"&&saved){SmsShutdownCancelled(client);std::cout<<"CANCELLED"<<std::endl;}else if(cmd=="die"&&saved){SmsDie(client);std::cout<<"DIE"<<std::endl;}else std::cout<<"BAD_COMMAND"<<std::endl;}}
IceFreeListenObjs(n,listeners);return 0;}
