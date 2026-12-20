#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>
// x86 test of rac-engine fix/wiiu-ee-pages: a PS2 page B (a PC's memory), the Wii U's memory M of the same state
// (RAC_PS2_EE_WORDS_BE: each 32-bit word host-native big-endian, so M's bytes = B's with each word reversed)
constexpr size_t P = 4096;
uint64_t le64(const uint8_t* p){uint64_t v=0;for(int i=7;i>=0;--i)v=v<<8|p[i];return v;}
uint64_t be64(const uint8_t* p){uint64_t v=0;for(int i=0;i<8;++i)v=v<<8|p[i];return v;}  // (a memcpy into u64 on the Wii U)
uint64_t hash(const uint8_t* p, bool wiiu){uint64_t a=0xcbf29ce484222325ull;for(size_t i=0;i<P;i+=8){uint64_t w=wiiu?be64(p+i):le64(p+i);if(wiiu)w=(w<<32)|(w>>32);a=(a^w)*0x100000001b3ull;a^=a>>29;}return a;}
void swap_words(uint8_t* d,const uint8_t* s){for(size_t i=0;i<P;i+=4){d[i]=s[i+3];d[i+1]=s[i+2];d[i+2]=s[i+1];d[i+3]=s[i];}}
int main(){std::mt19937 r(7);int bad=0;for(int t=0;t<1000;++t){uint8_t B[P],M[P],W[P],M2[P];for(auto&b:B)b=r();
 for(size_t i=0;i<P;i+=4){uint32_t v=B[i]|B[i+1]<<8|B[i+2]<<16|uint32_t(B[i+3])<<24;M[i]=v>>24;M[i+1]=v>>16;M[i+2]=v>>8;M[i+3]=v;}  // the Wii U's word, stored big-endian
 if(hash(B,false)!=hash(M,true))++bad;            // the same state, the same hash
 swap_words(W,M); if(std::memcmp(W,B,P))++bad;   // out: the Wii U's page on the wire = the PC's bytes
 swap_words(M2,B); if(std::memcmp(M2,M,P))++bad; // in: the PC's bytes into the Wii U's layout
}
std::printf("%s (%d)\n",bad?"FAIL":"PASS",bad);
// v0.1.5's bswap64 for comparison
uint8_t B[P],M[P];for(auto&b:B)b=r();for(size_t i=0;i<P;i+=4){M[i]=B[i+3];M[i+1]=B[i+2];M[i+2]=B[i+1];M[i+3]=B[i];}
uint64_t a=0xcbf29ce484222325ull;for(size_t i=0;i<P;i+=8){uint64_t w=__builtin_bswap64(be64(M+i));a=(a^w)*0x100000001b3ull;a^=a>>29;}
std::printf("v0.1.5 bswap64 matches PC: %s\n",a==hash(B,false)?"yes":"no");}
