#include "../src/logic.hpp"
#include <cstdio>
#include <fstream>
#include <iterator>
int bad = 0, n = 0;
#define CHECK(x) do { n++; if (!(x)) { bad++; printf("FALHOU: %s\n", #x); } } while (0)
int main(int, char** v) {
    using namespace lz;
    CHECK(sameName("K", " k ")); CHECK(!sameName("K", "Kocmoc")); CHECK(!sameName("Bloodbath", "Bloodbath SP")); CHECK(sameName("Back on Track", "back on track"));
    for (auto s : {"Bloodbath SP", "Bloodbath sp 3", "bloodbath startpos", "Bloodbath Start Pos", "BloodbathSP", "SP Bloodbath", "Bloodbath StartPos v2", "Bloodbath (sp)", "Bloodbath 12sp", "Bloodbath starpos"}) { if (!isStartPosCopy(s, "Bloodbath")) printf("-> %s\n", s); CHECK(isStartPosCopy(s, "Bloodbath")); }
    for (auto s : {"Bloodbath", "Bloodbath Spam", "Bloodbath layout", "Bloodbath Special", "Spacebath", "sp", "Bloodlust SP"}) { if (isStartPosCopy(s, "Bloodbath")) printf("-> %s\n", s); CHECK(!isStartPosCopy(s, "Bloodbath")); }
    CHECK(isStartPosCopy("Abyss of Darkne sp", "Abyss of Darkness")); CHECK(isStartPosCopy("K sp", "K")); CHECK(!isStartPosCopy("K", "K")); CHECK(!isStartPosCopy("Start Over", "Start Over")); CHECK(!isStartPosCopy("Start Over 2", "Start Over"));
    CHECK(cutQuery("Bloodbath", " sp") == "Bloodbath sp"); CHECK(cutQuery("Abyss of Darkness XX", " sp").size() <= 20);
    std::ifstream f(v[1]); std::string lvl((std::istreambuf_iterator<char>(f)), {}); int c = 0; auto sp = startPosObjects(lvl, &c);
    printf("Holy Mary: %d StartPos\n", c); CHECK(c == 5); CHECK(sp.find("kA21,1") == std::string::npos);
    int c2 = 0; startPosObjects(withStartPos("kA1,0;1,1,2,15,3,15", sp), &c2); CHECK(c2 == c); int c3 = 0; startPosObjects("kA1,0;1,1,2,15;1,310,2,5;", &c3); CHECK(c3 == 0);
    printf("%d testes, %d falhas\n", n, bad); return bad;
}
