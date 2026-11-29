#ifndef ROCK_EXPANSION_POLICY_H
#define ROCK_EXPANSION_POLICY_H
#include <algorithm>
#include <cstdlib>
#include <array>
#include <vector>
#include <limits>
#include <dunecity/SpatialFields.h>
namespace RockExpansionPolicy {
// home: within the house's build range now (only read when choose() is given an ownFormationGap).
struct Tile { bool rock=false, free=false, walkable=false, owned=false, unsafe=false, home=false; };
struct Site { int x=-1,y=-1,room=0,clearance=0,distance=0,baseDistance=0; bool valid() const { return x>=0; } };
// Diagnostics only: every free, safe 2x2 of rock counted once under the first rule that refuses it
// (its formation holds this house's own building, the formation is too small, no safe ground route,
// another colonist's formation, too little room around it, an enemy within 12 tiles), or as eligible;
// only* counts the sites that one rule alone refuses, dangerRoute the unreachable ones a route over
// unsafe ground would reach, starts the route search's start tiles. With an ownFormationGap: onlyOwnedNear
// splits the onlyOwned sites by their distance to the build range (0, 1-2, 3 up to the gap); ownFar counts the
// sites on a formation holding this house's buildings that clear the gap, ownFarFirst under the first other
// rule that refuses them (small, unreachable, reserved, room, enemy) and ownFarEligible those none refuses.
struct Rejects {
    int owned=0, small=0, unreachable=0, reserved=0, room=0, enemy=0, eligible=0;
    int onlyOwned=0, onlySmall=0, onlyUnreachable=0, onlyReserved=0, onlyRoom=0, onlyEnemy=0, dangerRoute=0, starts=0;
    std::array<int,3> onlyOwnedNear{};
    int ownFar=0, ownFarEligible=0;
    std::array<int,5> ownFarFirst{};
};
// Safety and usable room are eligibility checks. Among eligible sites, main
// base distance is the first ranking key, never extra clearance or island size.
inline bool betterSite(const Site& candidate,const Site& best) {
    if(!best.valid()) return true;
    if(candidate.baseDistance!=best.baseDistance) return candidate.baseDistance<best.baseDistance;
    if(candidate.clearance!=best.clearance) return candidate.clearance>best.clearance;
    if(candidate.room!=best.room) return candidate.room>best.room;
    return candidate.distance<best.distance;
}
// Linear map survey: formations, reachable ground and summed local building
// space. No nested full-map searches or per-candidate pathfinding.
// ownFormationGap > 0 (AiRockExpansion while its city has nowhere left to zone): a formation that already
// holds this house's buildings also offers sites at least that many tiles (chessboard) from every tile in
// its build range. On a map of large shared formations that ground is the only other rock there is
// (Alkozeltser 4 Cities, 2026-11-29: refused only for its own buildings in the gate surveys that found none).
inline Site choose(int w,int h,const std::vector<Tile>& tiles,
                   const std::vector<int>& starts,const std::vector<int>& enemies,
                   const std::vector<int>& reserved, int mainBase=-1, int minimumRoom=48, int ownFormationGap=0,
                   Rejects* rejects=nullptr) {
    const int n=w*h;
    std::vector<int> component(n,-1),distance(n,-1),freeCount;
    std::vector<char> occupied;
    std::vector<int> queue; queue.reserve(n);
    // Formations are edge-connected rock: a building needs contiguous ground.
    for(int i=0;i<n;++i) if(tiles[i].rock && component[i]<0) {
        const int id=int(freeCount.size());
        queue.clear();queue.push_back(i);component[i]=id;
        int freeTiles=0; bool owned=false;
        auto visit=[&](int next) {if(tiles[next].rock&&component[next]<0){component[next]=id;queue.push_back(next);}};
        for(size_t j=0;j<queue.size();++j) {
            const int at=queue[j],x=at%w;
            freeTiles+=tiles[at].free;
            owned=owned||tiles[at].owned;
            if(x>0) visit(at-1);
            if(x+1<w) visit(at+1);
            if(at>=w) visit(at-w);
            if(at+w<n) visit(at+w);
        }
        freeCount.push_back(freeTiles);occupied.push_back(owned);
    }
    // Ground units drive in eight directions and the engine's path search has
    // no corner rule, so a vehicle squeezes diagonally between two buildings.
    // Reachability has to match, or an MCV boxed in on its four sides reads as
    // stranded and is never sent anywhere while its diagonal is open.
    std::vector<char> drivable(n);
    for(int i=0;i<n;++i) drivable[i]=tiles[i].walkable&&!tiles[i].unsafe;
    queue.clear();
    for(int i:starts) if(i>=0&&i<n&&drivable[i]&&distance[i]<0){distance[i]=0;queue.push_back(i);}
    for(size_t j=0;j<queue.size();++j) {
        const int at=queue[j],x=at%w,y=at/w,next=distance[at]+1;
        const int dx0=x>0?-1:0,dx1=x+1<w?1:0,dy0=y>0?-1:0,dy1=y+1<h?1:0;
        for(int dy=dy0;dy<=dy1;++dy) for(int dx=dx0;dx<=dx1;++dx) {
            const int k=at+dy*w+dx;
            if((dx||dy)&&drivable[k]&&distance[k]<0){distance[k]=next;queue.push_back(k);}
        }
    }
    std::vector<int> sum((w+1)*(h+1));
    for(int y=0;y<h;++y) {
        int run=0;
        for(int x=0;x<w;++x) {
            const int i=y*w+x;
            run+=int(tiles[i].rock&&tiles[i].free&&!tiles[i].unsafe);
            sum[(y+1)*(w+1)+x+1]=sum[y*(w+1)+x+1]+run;
        }
    }
    // One MCV per new formation. A reserved tile blocks exactly the formation
    // it lies in, so flagging that formation once answers the per-candidate
    // "any reserved tile in my component" scan for every site.
    std::vector<bool> reservedComponent(freeCount.size(),false);
    for(int r:reserved) if(component[r]>=0) reservedComponent[component[r]]=true;
    // Chebyshev distance to the nearest enemy, capped at w+h (the clearance of
    // a map without enemies), replacing a min over every enemy per candidate.
    // The forward pass relays from left/up-left/up/up-right, the backward pass
    // from the mirror (DuneCity::chessboardPasses). Together they are exact for
    // the chessboard metric: every tile has a shortest king path from its
    // nearest enemy made of a diagonal/vertical leg and a straight run along a
    // row, and those legs can always be ordered forward steps first, backward
    // steps second. Every in-map distance is below w+h, so the result is
    // the old min(w+h, distance to each enemy) tile by tile.
    // An enemy index is decoded as before, (e%w, e/w); one that decodes off the
    // map (an aircraft beyond the edge) cannot seed the field and is measured
    // directly per candidate, as the old loop measured every enemy.
    std::vector<int> enemyDistance(n,w+h);
    std::vector<std::pair<int,int>> offMapEnemies;
    if(n>0) for(int e:enemies) {
        const int ex=e%w,ey=e/w;
        if(ex>=0&&ey>=0&&ey<h) enemyDistance[ey*w+ex]=0;
        else offMapEnemies.emplace_back(ex,ey);
    }
    DuneCity::chessboardPasses(enemyDistance,w,h);
    // Chessboard distance to the house's current build range, for ownFormationGap.
    std::vector<int> homeDistance;
    if(ownFormationGap>0) {
        homeDistance.assign(n,w+h);
        for(int i=0;i<n;++i) if(tiles[i].home) homeDistance[i]=0;
        DuneCity::chessboardPasses(homeDistance,w,h);
    }
    // Diagnostics only: the same route search over unsafe ground too.
    std::vector<char> anyRoute;
    if(rejects) {
        anyRoute.assign(n,0);
        queue.clear();
        for(int i:starts) if(i>=0&&i<n&&tiles[i].walkable&&!anyRoute[i]){anyRoute[i]=1;queue.push_back(i);++rejects->starts;}
        for(size_t j=0;j<queue.size();++j) {
            const int at=queue[j],x=at%w,y=at/w;
            for(int dy=y>0?-1:0;dy<=(y+1<h?1:0);++dy) for(int dx=x>0?-1:0;dx<=(x+1<w?1:0);++dx) {
                const int k=at+dy*w+dx;
                if((dx||dy)&&tiles[k].walkable&&!anyRoute[k]){anyRoute[k]=1;queue.push_back(k);}
            }
        }
    }
    Site best;
    for(int y=0;y<h-1;++y) for(int x=0;x<w-1;++x) {
        const int i=y*w+x,c=component[i];
        if(c<0)continue;
        bool valid=true;
        for(int d:{0,1,w,w+1}) if(!tiles[i+d].rock||!tiles[i+d].free||tiles[i+d].unsafe)valid=false;
        if(!valid)continue;
        const int x0=std::max(0,x-6),x1=std::min(w,x+8),y0=std::max(0,y-6),y1=std::min(h,y+8);
        const int room=sum[y1*(w+1)+x1]-sum[y0*(w+1)+x1]-sum[y1*(w+1)+x0]+sum[y0*(w+1)+x0];
        int clearance=enemyDistance[i];
        for(const auto& [ex,ey]:offMapEnemies) clearance=std::min(clearance,std::max(std::abs(x-ex),std::abs(y-ey)));
        // Every tile of the 2x2 site has to clear the gap.
        int homeGap=ownFormationGap>0 ? ownFormationGap : 0;
        if(ownFormationGap>0) for(int d:{0,1,w,w+1}) homeGap=std::min(homeGap,homeDistance[i+d]);
        const bool farFromHome=ownFormationGap>0&&homeGap>=ownFormationGap;
        const bool fails[6]={occupied[c]&&!farFromHome,freeCount[c]<minimumRoom,distance[i]<0,bool(reservedComponent[c]),
                             room<minimumRoom,clearance<12};
        if(rejects) {
            int* first[6]={&rejects->owned,&rejects->small,&rejects->unreachable,&rejects->reserved,&rejects->room,&rejects->enemy};
            int* only[6]={&rejects->onlyOwned,&rejects->onlySmall,&rejects->onlyUnreachable,&rejects->onlyReserved,
                          &rejects->onlyRoom,&rejects->onlyEnemy};
            int count=0,which=-1;
            for(int k=0;k<6;++k) if(fails[k]) {++count; if(which<0) which=k;}
            if(which>=0) ++*first[which]; else ++rejects->eligible;
            if(count==1) ++*only[which];
            if(fails[2]&&anyRoute[i]) ++rejects->dangerRoute;
            if(count==1&&which==0&&ownFormationGap>0) ++rejects->onlyOwnedNear[homeGap==0 ? 0 : homeGap<3 ? 1 : 2];
            if(occupied[c]&&farFromHome) {
                ++rejects->ownFar;
                if(which<0) ++rejects->ownFarEligible; else ++rejects->ownFarFirst[which-1];
            }
        }
        if(fails[0]||fails[1]||fails[2]||fails[3]||fails[4]||fails[5])continue;
        // Manhattan map distance from the main construction yard. MCV BFS
        // remains the independent reachability check and final travel tie-break.
        const int baseDistance=mainBase>=0 ? std::abs(x-mainBase%w)+std::abs(y-mainBase/w) : distance[i];
        const Site candidate{x,y,room,clearance,distance[i],baseDistance};
        if(betterSite(candidate,best))best=candidate;
    }
    return best;
}
}
#endif
