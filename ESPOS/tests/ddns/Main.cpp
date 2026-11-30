#include <ddns/Ddns.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
using Socket=SOCKET;using Length=int;
constexpr Socket bad=INVALID_SOCKET;
void closeSocket(Socket s){closesocket(s);}
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
using Socket=int;using Length=socklen_t;
constexpr Socket bad=-1;
void closeSocket(Socket s){::close(s);}
#endif
using namespace espos::ddns;
namespace {
unsigned checks{};
#define CHECK(expression) do{++checks;if(!(expression))throw std::runtime_error(std::string("Line ")+std::to_string(__LINE__)+": "+#expression);}while(false)
Address address(std::string_view text){Address a;CHECK(parseAddress(text,a));return a;}
Config config(){Config c;c.allowUnsignedUpdates=true;c.zone="example.test";c.server.address=address("127.0.0.1");return c;}
Update update(){return {"device.example.test",{Action::Replace,address("192.0.2.123")},{Action::Keep,{}}};}
std::uint16_t get16(const std::vector<std::uint8_t>& p,std::size_t at){CHECK(at+2<=p.size());return static_cast<std::uint16_t>((p[at]<<8)|p[at+1]);}
std::uint32_t get32(const std::vector<std::uint8_t>& p,std::size_t at){return (static_cast<std::uint32_t>(get16(p,at))<<16)|get16(p,at+2);}
void set16(std::vector<std::uint8_t>& p,std::size_t at,std::uint16_t value){p.at(at)=static_cast<std::uint8_t>(value>>8);p.at(at+1)=static_cast<std::uint8_t>(value);}
std::string readName(const std::vector<std::uint8_t>& p,std::size_t& at){std::string out;while(at<p.size()&&p[at]){const auto length=p.at(at++);CHECK(length<=63&&at+length<p.size());if(!out.empty())out+='.';out.append(reinterpret_cast<const char*>(p.data()+at),length);at+=length;}CHECK(at<p.size());++at;return out;}
std::vector<std::uint8_t> encoded(Config c,Update u){std::array<std::uint8_t,maxPacketBytes> out{};std::size_t n=99;CHECK(encodeUpdate(c,u,0x1234,out,n));return {out.begin(),out.begin()+n};}
struct FixedRuntime:Runtime{bool success{true};unsigned calls{};bool randomId(std::uint16_t& out)noexcept override{++calls;out=0x1234;return success;}};
struct Mock:Transport{
    std::vector<Protocol> protocols;std::vector<std::uint8_t> request;Error first{Error::None};std::uint16_t flags{0xa800};bool echo{};bool overflow{};
    Result exchange(Protocol protocol,const Endpoint&,std::span<const std::uint8_t> input,std::span<std::uint8_t> out,std::size_t& n,std::uint32_t)noexcept override{
        protocols.push_back(protocol);request.assign(input.begin(),input.end());
        if(protocols.size()==1&&first!=Error::None)return {first};
        n=echo?input.size():12;std::fill(out.begin(),out.end(),std::uint8_t{0});if(echo)std::copy(input.begin(),input.end(),out.begin());
        out[0]=input[0];out[1]=input[1];out[2]=static_cast<std::uint8_t>(flags>>8);out[3]=static_cast<std::uint8_t>(flags);if(overflow)n=out.size()+1;return {};
    }
};
void codecTests(){
    auto c=config();auto u=update();auto packet=encoded(c,u);
    CHECK(get16(packet,0)==0x1234&&get16(packet,2)==0x2800&&get16(packet,4)==1&&get16(packet,6)==0&&get16(packet,8)==2&&get16(packet,10)==0);
    std::size_t at=12;CHECK(readName(packet,at)=="example.test");CHECK(get16(packet,at)==6&&get16(packet,at+2)==1);at+=4;
    CHECK(readName(packet,at)=="device.example.test");CHECK(get16(packet,at)==1&&get16(packet,at+2)==255&&get32(packet,at+4)==0&&get16(packet,at+8)==0);at+=10;
    CHECK(readName(packet,at)=="device.example.test");CHECK(get16(packet,at)==1&&get16(packet,at+2)==1&&get32(packet,at+4)==300&&get16(packet,at+8)==4);at+=10;
    CHECK(std::equal(packet.begin()+at,packet.end(),u.ipv4.address.bytes.begin())&&packet.size()-at==4);
    u.ipv6={Action::Replace,address("2001:db8::beef")};packet=encoded(c,u);CHECK(get16(packet,8)==4);
    at=12;readName(packet,at);at+=4;
    for(unsigned i=0;i<4;++i){CHECK(readName(packet,at)=="device.example.test");const auto type=get16(packet,at),cls=get16(packet,at+2),len=get16(packet,at+8);CHECK(type==(i<2?1:28));CHECK(cls==(i%2?1:255));CHECK(len==(i%2?(i<2?4:16):0));at+=10+len;}
    CHECK(at==packet.size());
    u.ipv4.action=Action::Remove;u.ipv6.action=Action::Keep;packet=encoded(c,u);CHECK(get16(packet,8)==1);CHECK(packet[packet.size()-1]==0);
    u.ipv4.action=Action::Keep;u.ipv6.action=Action::Remove;packet=encoded(c,u);at=12;readName(packet,at);at+=4;readName(packet,at);CHECK(get16(packet,at)==28&&get16(packet,at+2)==255);
    std::array<std::uint8_t,maxPacketBytes> bytes{};std::size_t n=42;
    auto invalid=[&](Config cfg,Update req,Error e){CHECK(encodeUpdate(cfg,req,1,bytes,n).error==e);CHECK(n==0);};
    c.allowUnsignedUpdates=false;invalid(c,update(),Error::UnsignedUpdatesDisabled);c=config();
    for(const auto* name:{"",".bad.example.test","a..example.test","-a.example.test","a-.example.test","*.example.test","a_b.example.test","a/example.test","a.example.test.."}){u=update();u.hostname=name;invalid(c,u,Error::InvalidName);}
    for(const auto* name:{"notexample.test","device.example.test.evil","other.test"}){u=update();u.hostname=name;invalid(c,u,Error::OutsideZone);}
    u=update();u.hostname="DeViCe.Example.Test.";CHECK(encoded(c,u)==encoded(c,update()));
    const std::string tooLongLabel(64,'a');u.hostname=tooLongLabel;invalid(c,u,Error::InvalidName);
    const std::string longest=std::string(63,'a')+'.'+std::string(63,'b')+'.'+std::string(63,'c')+'.'+std::string(61,'d');c.zone=longest;u.hostname=longest;CHECK(encoded(c,u).size()>512);
    std::string tooLong=longest+'x';u.hostname=tooLong;invalid(c,u,Error::InvalidName);c=config();u=update();
    u.ipv4.address=address("2001:db8::1");invalid(c,u,Error::InvalidAddress);u=update();u.ipv4.address=address("0.0.0.0");invalid(c,u,Error::InvalidAddress);
    u=update();u.ipv4.action=Action::Keep;invalid(c,u,Error::NoChanges);u=update();c.timeoutMs=0;invalid(c,u,Error::InvalidConfig);c=config();c.ttlSeconds=0x80000000;invalid(c,u,Error::InvalidConfig);
    CHECK(encodeUpdate(config(),update(),1,std::span<std::uint8_t>(bytes).first(12),n).error==Error::BufferTooSmall&&n==0);
    Address unchanged=address("192.0.2.1");auto before=unchanged;CHECK(!parseAddress("example.test",unchanged));CHECK(unchanged.bytes==before.bytes&&unchanged.family==before.family);
    CHECK(!parseAddress(std::string_view("1.2.3.4\0bad",11),unchanged));
    for(const auto* literal:{"::","::1","2001:DB8:0:1::beef","1:2:3:4:5:6:7:8","1:2:3:4:5:6:7::","::ffff:192.0.2.1","1:2:3:4:5:6:192.0.2.1"}){
        Address parsed;CHECK(parseAddress(literal,parsed));std::array<std::uint8_t,16> native{};CHECK(inet_pton(AF_INET6,literal,native.data())==1);CHECK(parsed.family==Family::IPv6&&parsed.bytes==native);
    }
    for(const auto* literal:{":",":::1","1::2::3","1:2:3:4:5:6:7:8::","1:2:3:4:5:6:7:8:9","1:2:3:4:5:6:7:","12345::1","::ffff:192.0.2.999","::ffff:192.0.02.1","1.2.3.04","256.1.2.3","1.2.3","fe80::1%2"})CHECK(!parseAddress(literal,unchanged));
}
void responseTests(){
    std::vector<std::uint8_t> p(12);set16(p,0,0x1234);set16(p,2,0xa800);CHECK(decodeResponse(p,0x1234,"example.test"));
    CHECK(decodeResponse(p,7,"example.test").error==Error::TransactionMismatch);
    for(unsigned code=1;code<16;++code){set16(p,2,static_cast<std::uint16_t>(0xa800|code));auto r=decodeResponse(p,0x1234,"example.test");CHECK(r.error==Error::ServerRejected&&r.rcode==code);}
    set16(p,2,0xaa00);CHECK(decodeResponse(p,0x1234,"example.test").error==Error::Truncated);
    set16(p,2,0x8000);CHECK(decodeResponse(p,0x1234,"example.test").error==Error::MalformedResponse);
    auto echo=encoded(config(),update());set16(echo,2,0xa800);CHECK(decodeResponse(echo,0x1234,"EXAMPLE.TEST."));
    CHECK(decodeResponse(echo,0x1234,"wrong.test").error==Error::MalformedResponse);
    for(std::size_t n=0;n<echo.size();++n)CHECK(!decodeResponse(std::span<const std::uint8_t>(echo).first(n),0x1234,"example.test"));
    auto compressed=echo;std::size_t at=12;readName(compressed,at);at+=4;const auto nameStart=at;readName(compressed,at);
    // Point the echoed owner at the zone; structurally valid compressed names.
    compressed.erase(compressed.begin()+nameStart,compressed.begin()+at);compressed.insert(compressed.begin()+nameStart,{0xc0,0x0c});CHECK(decodeResponse(compressed,0x1234,"example.test"));
    compressed[nameStart+1]=static_cast<std::uint8_t>(nameStart);CHECK(!decodeResponse(compressed,0x1234,"example.test")); // Self reference.
    p.assign(12,0);set16(p,0,0x1234);set16(p,2,0xa800);set16(p,10,65535);CHECK(!decodeResponse(p,0x1234,"example.test"));
    set16(p,10,0);p.push_back(0);CHECK(!decodeResponse(p,0x1234,"example.test"));
    std::uint32_t random=0x91827364;std::array<std::uint8_t,257> fuzz{};
    for(unsigned i=0;i<20000;++i){
        for(auto& b:fuzz){random^=random<<13;random^=random>>17;random^=random<<5;b=static_cast<std::uint8_t>(random);}
        if(i%2){ // Mutate valid section/name/RDLENGTH data, beyond header rejection.
            std::copy(echo.begin(),echo.end(),fuzz.begin());
            const auto position=12+random%(echo.size()-12);fuzz[position]^=static_cast<std::uint8_t>((random>>8)|1);
            (void)decodeResponse(std::span<const std::uint8_t>(fuzz).first(echo.size()),0x1234,"example.test");
        }else{fuzz[0]=0x12;fuzz[1]=0x34;(void)decodeResponse(std::span<const std::uint8_t>(fuzz).first(i%fuzz.size()),0x1234,"example.test");}
    }
}
void clientTests(){
    FixedRuntime runtime;Mock mock;Client client(mock,runtime);CHECK(client.publish(config(),update()));CHECK(mock.protocols==std::vector<Protocol>{Protocol::Tcp});
    mock={};mock.echo=true;CHECK(client.publish(config(),update()));
    auto c=config();c.protocol=Protocol::Udp;
    for(auto reason:{Error::Truncated,Error::ResponseTooLarge}){mock={};mock.first=reason;CHECK(client.publish(c,update()));CHECK((mock.protocols==std::vector<Protocol>{Protocol::Udp,Protocol::Tcp}));}
    mock={};mock.flags=0xa805;auto r=client.publish(c,update());CHECK(r.error==Error::ServerRejected&&r.rcode==5&&mock.protocols.size()==1);
    mock={};mock.overflow=true;CHECK(client.publish(c,update()).error==Error::MalformedResponse);
    mock={};runtime.success=false;CHECK(client.publish(c,update()).error==Error::EntropyFailure&&mock.protocols.empty());runtime.success=true;
    mock={};const auto longName=std::string(63,'a')+'.'+std::string(63,'b')+'.'+std::string(63,'c')+'.'+std::string(61,'d');c.zone=longName;auto u=update();u.hostname=longName;CHECK(client.publish(c,u));CHECK(mock.protocols==std::vector<Protocol>{Protocol::Tcp});
}
bool ready(Socket socket){fd_set readers;FD_ZERO(&readers);FD_SET(socket,&readers);timeval time{2,0};return select(
#ifdef _WIN32
0,
#else
socket+1,
#endif
&readers,nullptr,nullptr,&time)>0;}
bool readExact(Socket socket,std::span<std::uint8_t> bytes){while(!bytes.empty()){if(!ready(socket))return false;auto n=recv(socket,reinterpret_cast<char*>(bytes.data()),static_cast<int>(bytes.size()),0);if(n<=0)return false;bytes=bytes.subspan(static_cast<std::size_t>(n));}return true;}
struct Server {
    Socket socket{bad};Endpoint endpoint{};std::thread worker;bool passed{};
    Server(bool tcp,int mode){socket=::socket(AF_INET,tcp?SOCK_STREAM:SOCK_DGRAM,0);CHECK(socket!=bad);sockaddr_in local{};local.sin_family=AF_INET;local.sin_addr.s_addr=htonl(INADDR_LOOPBACK);CHECK(bind(socket,reinterpret_cast<sockaddr*>(&local),sizeof(local))==0);Length size=sizeof(local);CHECK(getsockname(socket,reinterpret_cast<sockaddr*>(&local),&size)==0);endpoint.address=address("127.0.0.1");endpoint.port=ntohs(local.sin_port);if(tcp)CHECK(listen(socket,1)==0);
        worker=std::thread([this,tcp,mode]{if(!ready(socket))return;Socket connection=socket;sockaddr_storage peer{};Length length=sizeof(peer);std::array<std::uint8_t,maxPacketBytes> request{};std::size_t n{};
            if(tcp){connection=accept(socket,nullptr,nullptr);if(connection==bad)return;std::array<std::uint8_t,2> prefix{};if(!readExact(connection,prefix)){closeSocket(connection);return;}n=(prefix[0]<<8)|prefix[1];if(n>request.size()||!readExact(connection,std::span<std::uint8_t>(request).first(n))){closeSocket(connection);return;}}
            else{const auto count=recvfrom(socket,reinterpret_cast<char*>(request.data()),static_cast<int>(request.size()),0,reinterpret_cast<sockaddr*>(&peer),&length);if(count<12)return;n=static_cast<std::size_t>(count);}
            if(n<12){if(tcp)closeSocket(connection);return;}
            passed=(request[2]==0x28&&request[4]==0&&request[5]==1&&request[8]==0&&request[9]==2);
            if(mode==1){std::this_thread::sleep_for(std::chrono::milliseconds(120));if(tcp)closeSocket(connection);return;}
            std::array<std::uint8_t,14> reply{};reply[0]=0;reply[1]=12;reply[2]=request[0];reply[3]=request[1];reply[4]=0xa8;
            if(tcp){if(mode==2){reply[0]=0x20;reply[1]=0;}(void)send(connection,reinterpret_cast<const char*>(reply.data()),1,0);(void)send(connection,reinterpret_cast<const char*>(reply.data()+1),static_cast<int>(reply.size()-1),0);closeSocket(connection);}
            else{auto wrong=reply;wrong[2]^=1;(void)sendto(socket,reinterpret_cast<const char*>(wrong.data()+2),12,0,reinterpret_cast<sockaddr*>(&peer),length);(void)sendto(socket,reinterpret_cast<const char*>(reply.data()+2),12,0,reinterpret_cast<sockaddr*>(&peer),length);}
        });
    }
    ~Server(){if(worker.joinable())worker.join();if(socket!=bad)closeSocket(socket);}
};
void socketTests(){SocketTransport transport;FixedRuntime runtime;Client client(transport,runtime);
    for(bool tcp:{true,false})for(int mode:{0,1}){Server server(tcp,mode);auto c=config();c.server=server.endpoint;c.protocol=tcp?Protocol::Tcp:Protocol::Udp;c.timeoutMs=mode?30:1000;auto r=client.publish(c,update());CHECK(mode?r.error==Error::Timeout:static_cast<bool>(r));server.worker.join();CHECK(server.passed);}
    Server tooBig(true,2);auto c=config();c.server=tooBig.endpoint;CHECK(client.publish(c,update()).error==Error::ResponseTooLarge);tooBig.worker.join();CHECK(tooBig.passed);
    std::uint16_t random{};CHECK(systemRuntime().randomId(random));
}
}
int main(){
#ifdef _WIN32
    WSADATA data{};if(WSAStartup(MAKEWORD(2,2),&data))return 2;
#endif
    try{codecTests();responseTests();clientTests();socketTests();std::printf("DDNS: %u checks passed; 20,000 parser fuzz cases and real UDP/TCP loopback passed\n",checks);}
    catch(const std::exception& e){std::fprintf(stderr,"DDNS: %s\n",e.what());return 1;}
#ifdef _WIN32
    WSACleanup();
#endif
}
