#pragma once
#import "Localization.h"
// One request per local connection. Only the command-line process opens
// user-supplied files. The editor never accepts a path, URL or shell command.
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <fcntl.h>
#include <unistd.h>
#include <cerrno>
#include <chrono>
#include <time.h>
#include <cstdio>

namespace overtone::ipc {
constexpr NSUInteger limit=2*1024*1024;
// Shared system clock, measured before connecting. A delayed request must not
// begin a change after its caller has already given up waiting for a reply.
inline uint64_t milliseconds(){return clock_gettime_nsec_np(CLOCK_MONOTONIC)/1000000;}
inline bool currentDeadline(NSDictionary *q){
    NSNumber *deadline=q[@"deadline"];
    uint64_t now=milliseconds();
    return [deadline isKindOfClass:NSNumber.class] && deadline.unsignedLongLongValue>now &&
           deadline.unsignedLongLongValue<=now+2000;
}
using Handler=NSDictionary *(^)(NSDictionary *);
inline NSDictionary *failure(NSString *why){
    return @{@"ok":@NO,@"error":why?:OT(@"Команда отклонена.")};
}
inline NSData *encode(NSDictionary *reply){
    NSMutableDictionary *object=[reply mutableCopy];
    object[@"version"]=@1;
    if(!object || ![NSJSONSerialization isValidJSONObject:object])return nil;
    NSData *bytes=[NSJSONSerialization dataWithJSONObject:object options:0 error:nullptr];
    return bytes.length<=limit?bytes:nil;
}
inline NSDictionary *decode(NSData *data){
    if(!data.length || data.length>limit)return nil;
    id obj=[NSJSONSerialization JSONObjectWithData:data options:0 error:nullptr];
    if(![obj isKindOfClass:NSDictionary.class] || ![obj[@"version"] isEqual:@1])return nil;
    return obj;
}
inline bool address(pid_t pid,sockaddr_un &a){
    char dir[sizeof(a.sun_path)]{};
    size_t size=confstr(_CS_DARWIN_USER_TEMP_DIR,dir,sizeof(dir));
    struct stat st{};
    if(!size || size>sizeof(dir) || stat(dir,&st) || !S_ISDIR(st.st_mode) ||
       st.st_uid!=geteuid() || (st.st_mode&077))return false;
    a.sun_family=AF_UNIX;a.sun_len=sizeof(a);
    int n=std::snprintf(a.sun_path,sizeof(a.sun_path),"%s/overtone-%d.sock",dir,pid);
    return n>0 && size_t(n)<sizeof(a.sun_path);
}
inline bool prepare(int fd){
    uid_t uid;gid_t group;
    int flags=fcntl(fd,F_GETFL);
    timeval wait{3,0};
    return flags!=-1 && !fcntl(fd,F_SETFL,flags&~O_NONBLOCK) && !fcntl(fd,F_SETFD,FD_CLOEXEC) &&
           !getpeereid(fd,&uid,&group) && uid==geteuid() &&
           !setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&wait,sizeof(wait)) &&
           !setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&wait,sizeof(wait));
}
inline bool sendAll(int fd,NSData *data){
    if(!data.length)return false;
    auto dataBytes=static_cast<const char *>(data.bytes);
    for(NSUInteger offset=0;offset<data.length;){
        ssize_t n=write(fd,dataBytes+offset,data.length-offset);
        if(n<0 && errno==EINTR)continue;
        if(n<=0)return false;
        offset+=n;
    }
    return shutdown(fd,SHUT_WR)==0;
}
inline NSData *readAll(int fd){
    NSMutableData *data=[NSMutableData data];
    char buf[8192];
    auto end=std::chrono::steady_clock::now()+std::chrono::seconds(4);
    for(;;){
        ssize_t n=read(fd,buf,sizeof(buf));
        if(n<0 && errno==EINTR)continue;
        if(n==0)return data;
        if(n<0 || data.length+n>limit || std::chrono::steady_clock::now()>end)return nil;
        [data appendBytes:buf length:n];
    }
}
inline dispatch_source_t serve(Handler handler){
    sockaddr_un a{};
    if(!address(getpid(),a))return nil;
    int listener=socket(AF_UNIX,SOCK_STREAM,0);
    if(listener<0)return nil;
    if(fcntl(listener,F_SETFD,FD_CLOEXEC) || fcntl(listener,F_SETFL,O_NONBLOCK) ||
       bind(listener,reinterpret_cast<sockaddr *>(&a),sizeof(a))){ close(listener);return nil; }
    if(chmod(a.sun_path,0600) || listen(listener,4)){close(listener);unlink(a.sun_path);return nil;}
    auto queue=dispatch_queue_create("local.haleq.commands",DISPATCH_QUEUE_SERIAL);
    auto server=dispatch_source_create(DISPATCH_SOURCE_TYPE_READ,listener,0,queue);
    if(!server){close(listener);unlink(a.sun_path);return nil;}
    dispatch_source_set_cancel_handler(server,^{close(listener);});
    dispatch_source_set_event_handler(server,^{
        @autoreleasepool {
            int peer=accept(listener,nullptr,nullptr);
            if(peer<0)return;
            if(prepare(peer)){
                NSDictionary *request=decode(readAll(peer));
                __block NSDictionary *reply=nil;
                if(request)dispatch_sync(dispatch_get_main_queue(),^{
                    reply=currentDeadline(request)?handler(request):failure(OT(@"Срок команды истёк. Повторите предпросмотр."));
                });
                NSData *bytes=encode(reply);
                sendAll(peer,bytes?:encode(failure(OT(@"Команда недоступна или данные некорректны. Проверьте status."))));
            }
            close(peer);
        }
    });
    dispatch_resume(server);
    return server;
}
inline void stop(dispatch_source_t server){
    if(!server)return;
    dispatch_source_cancel(server);
    sockaddr_un a{};
    if(address(getpid(),a))unlink(a.sun_path);
}
inline NSDictionary *request(pid_t pid,NSDictionary *q,uint64_t deadline=milliseconds()+2000){
    sockaddr_un a{};
    NSMutableDictionary *message=[q mutableCopy];
    message[@"deadline"]=@(deadline);
    NSData *bytes=encode(message);
    if(!bytes)return failure(OT(@"Команда превышает 2 МиБ или содержит неверные данные."));
    if(!address(pid,a))return failure(OT(@"Недоступен личный каталог macOS."));
    int fd=socket(AF_UNIX,SOCK_STREAM,0);
    if(fd<0)return failure(OT(@"Не удалось создать локальное соединение."));
    pid_t peer=0;
    socklen_t length=sizeof(peer);
    bool connected=!connect(fd,reinterpret_cast<sockaddr *>(&a),sizeof(a)) && prepare(fd) &&
        !getsockopt(fd,SOL_LOCAL,LOCAL_PEERPID,&peer,&length) && peer==pid;
    NSDictionary *reply=connected && sendAll(fd,bytes)?decode(readAll(fd)):nil;
    close(fd);
    if(!connected)return failure(OT(@"В окне Overtone включите «Overtone → Разрешить управление через CLI»."));
    return reply?:failure(OT(@"Нет ответа. Проверьте status перед повторением команды."));
}
}
