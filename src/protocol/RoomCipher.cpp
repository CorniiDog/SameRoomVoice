#include "protocol/RoomCipher.hpp"
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>
#include <openssl/crypto.h>
#include <chrono>
#include <memory>
#include <stdexcept>
#include <algorithm>
namespace srv { namespace {
using Bytes=std::vector<std::uint8_t>;
constexpr std::size_t header=24, tag=16, maxPayload=1100;
void append(Bytes& b,std::uint64_t v,unsigned n){while(n--)b.push_back(static_cast<unsigned char>(v>>(8*n)));}
std::uint64_t read(std::span<const std::uint8_t> b,unsigned p,unsigned n){std::uint64_t r=0;while(n--)r=(r<<8)|b[p++];return r;}
std::array<unsigned char,32> hmac(const std::array<unsigned char,32>& k,std::span<const unsigned char> b){std::array<unsigned char,32> r{};unsigned n=0;if(!HMAC(EVP_sha256(),k.data(),32,b.data(),b.size(),r.data(),&n)||n!=32)throw std::runtime_error("HMAC failed");return r;}
int nibble(char c){if(c>='0'&&c<='9')return c-'0';if(c>='a'&&c<='f')return c-'a'+10;if(c>='A'&&c<='F')return c-'A'+10;return -1;}
using Ctx=std::unique_ptr<EVP_CIPHER_CTX,decltype(&EVP_CIPHER_CTX_free)>;
}
std::string generateRoomCode(){std::array<unsigned char,16> b{};if(RAND_bytes(b.data(),b.size())!=1)throw std::runtime_error("RNG failed");std::string r;for(auto v:b){r+="0123456789abcdef"[v>>4];r+="0123456789abcdef"[v&15];}return r;}
std::uint64_t randomSession(){std::uint64_t x=0;do{if(RAND_bytes(reinterpret_cast<unsigned char*>(&x),sizeof(x))!=1)throw std::runtime_error("RNG failed");}while(!x);return x;}
std::uint64_t currentEpoch(){return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count()/epochSeconds;}
RoomCipher::RoomCipher(std::string_view code){std::string clean;for(char c:code)if(c!='-'&&c!=' ')clean+=c;if(clean.size()!=32)throw std::invalid_argument("Room code must be 32 hexadecimal characters; generate a random code.");std::array<unsigned char,16> secret{};for(unsigned i=0;i<16;i++){int a=nibble(clean[2*i]),b=nibble(clean[2*i+1]);if(a<0||b<0)throw std::invalid_argument("Invalid room code");secret[i]=static_cast<unsigned char>(a*16+b);}const unsigned char salt[]="SameRoomVoice/v1/room";int ok=EVP_PBE_scrypt(reinterpret_cast<const char*>(secret.data()),secret.size(),salt,sizeof(salt)-1,16384,8,1,32*1024*1024,master_.data(),master_.size());OPENSSL_cleanse(secret.data(),secret.size());if(ok!=1)throw std::runtime_error("scrypt failed");}
RoomCipher::~RoomCipher(){OPENSSL_cleanse(master_.data(),master_.size());}
std::array<unsigned char,32> RoomCipher::key(std::uint64_t epoch)const{Bytes b={'S','R','V','1','/','e','p','o','c','h'};append(b,epoch,8);return hmac(master_,b);}
std::string RoomCipher::multicastGroup()const{const Bytes domain={'S','R','V','1','/','g','r','o','u','p'};auto h=hmac(master_,domain);return "239.192."+std::to_string(h[0])+"."+std::to_string(1+h[1]%254);}
std::vector<std::uint8_t> RoomCipher::seal(std::uint64_t session,std::uint32_t seq,std::uint64_t epoch,std::span<const std::uint8_t> payload)const{
 if(!session||payload.empty()||payload.size()>maxPayload)throw std::invalid_argument("invalid packet");
 Bytes b={'S','R','V',1};append(b,epoch,8);append(b,session,8);append(b,seq,4);b.resize(header+payload.size()+tag);auto k=key(epoch);Ctx c(EVP_CIPHER_CTX_new(),EVP_CIPHER_CTX_free);int n=0,m=0;
 if(!c||EVP_EncryptInit_ex(c.get(),EVP_chacha20_poly1305(),nullptr,k.data(),b.data()+12)!=1||EVP_EncryptUpdate(c.get(),nullptr,&n,b.data(),header)!=1||EVP_EncryptUpdate(c.get(),b.data()+header,&n,payload.data(),static_cast<int>(payload.size()))!=1||EVP_EncryptFinal_ex(c.get(),b.data()+header+n,&m)!=1||static_cast<std::size_t>(n+m)!=payload.size()||EVP_CIPHER_CTX_ctrl(c.get(),EVP_CTRL_AEAD_GET_TAG,tag,b.data()+header+payload.size())!=1)throw std::runtime_error("encrypt failed");
 return b;
}
bool RoomCipher::open(std::span<const std::uint8_t> b,std::uint64_t now,Packet& result)const{
 if(b.size()<=header+tag||b.size()>header+tag+maxPayload||b[0]!='S'||b[1]!='R'||b[2]!='V'||b[3]!=1)return false;
 auto epoch=read(b,4,8);if((epoch>now?epoch-now:now-epoch)>epochTolerance)return false;auto session=read(b,12,8);if(!session)return false;auto seq=static_cast<std::uint32_t>(read(b,20,4));auto k=key(epoch);Bytes plain(b.size()-header-tag);Ctx c(EVP_CIPHER_CTX_new(),EVP_CIPHER_CTX_free);int n=0,m=0;
 if(!c||EVP_DecryptInit_ex(c.get(),EVP_chacha20_poly1305(),nullptr,k.data(),b.data()+12)!=1||EVP_DecryptUpdate(c.get(),nullptr,&n,b.data(),header)!=1||EVP_DecryptUpdate(c.get(),plain.data(),&n,b.data()+header,static_cast<int>(plain.size()))!=1||EVP_CIPHER_CTX_ctrl(c.get(),EVP_CTRL_AEAD_SET_TAG,tag,const_cast<unsigned char*>(b.data()+b.size()-tag))!=1||EVP_DecryptFinal_ex(c.get(),plain.data()+n,&m)!=1||static_cast<std::size_t>(n+m)!=plain.size())return false;
 result={session,seq,epoch,std::move(plain)};return true;
}
bool ReplayWindow::accept(std::uint32_t s)noexcept{if(!initialized_){initialized_=true;highest_=s;bitmap_=1;return true;}if(s>highest_){auto d=s-highest_;bitmap_=d>=64?1:(bitmap_<<d)|1;highest_=s;return true;}auto d=highest_-s;if(d>=64||(bitmap_&(std::uint64_t(1)<<d)))return false;bitmap_|=std::uint64_t(1)<<d;return true;}
}
