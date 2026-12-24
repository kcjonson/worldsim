// usage: harness <kind> <seedFrom> <seedTo> <outfile> [verbose]
#include "globe/PathQuery.h"
#include "globe/PatchableMesh.h"
#include "globe/PlaceSamples.test.h"
#include "globe/Frame.h"
#include <glm/geometric.hpp>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <queue>
#include <numbers>
#include <unordered_set>
using namespace geometry; using namespace geometry::globe; using namespace geometry::globe::testing;
using M = glm::dvec2; // metres
struct Ring{ std::vector<M> c; double area; bool blockedGround; std::int64_t id; std::int64_t opening=-1; };
struct Seg{ M a,b; };
static double cr(M a,M b){return a.x*b.y-a.y*b.x;}
static double ds(M p,Seg s){M w=s.b-s.a;double q=glm::dot(w,w);double t=q>0?std::clamp(glm::dot(p-s.a,w)/q,0.0,1.0):0;return glm::length(p-s.a-w*t);}
static M nearOn(M p,Seg s){M w=s.b-s.a;double q=glm::dot(w,w);double t=q>0?std::clamp(glm::dot(p-s.a,w)/q,0.0,1.0):0;return s.a+w*t;}
static bool in(const std::vector<M>&r,M p){bool i=false;for(size_t k=0,j=r.size()-1;k<r.size();j=k++){if((r[k].y>p.y)!=(r[j].y>p.y)&&p.x<(r[j].x-r[k].x)*(p.y-r[k].y)/(r[j].y-r[k].y)+r[k].x)i=!i;}return i;}
struct World{ std::vector<Ring> rings; double half; std::vector<std::int64_t> walls; std::vector<std::int64_t> doors; std::vector<nav::DoorPortalOn<M>> portals;};
struct Belief{ bool truth; std::unordered_set<std::uint64_t> seg, open; };
static bool passable(const Ring&r,const Belief&b){ if(r.id<0)return false; if(b.truth) return r.opening>=0; if(!b.seg.count(r.id))return true; return r.opening>=0&&b.open.count(r.opening);}
struct Truth{
  std::vector<Seg> e; const World&w; const Belief&b; std::vector<std::vector<int>> bin; int n; double cell=0.5;
  std::vector<Seg> gaps;
  bool blocked(M p)const{ // smallest ring holding it decides
    if(std::abs(p.x)>=w.half||std::abs(p.y)>=w.half) return true;
    const Ring*best=nullptr; for(auto&r:w.rings) if((!best||r.area<best->area)&&in(r.c,p)) best=&r; return best&&!passable(*best,b);}
  Truth(const World&w,const Belief&b,double maxGap):w(w),b(b){
    std::vector<Seg> all; double h=w.half; M q[4]={{-h,-h},{h,-h},{h,h},{-h,h}};
    for(int i=0;i<4;i++) all.push_back({q[i],q[(i+1)%4]});
    for(auto&r:w.rings) for(size_t i=0;i<r.c.size();i++) all.push_back({r.c[i],r.c[(i+1)%r.c.size()]});
    for(size_t i=0;i<all.size();i++){ std::vector<double> t{0,1}; M d=all[i].b-all[i].a;
      for(size_t j=0;j<all.size();j++) if(i!=j){ M f=all[j].b-all[j].a; double den=cr(d,f); if(std::abs(den)<1e-12)continue; double u=cr(all[j].a-all[i].a,f)/den, v=cr(all[j].a-all[i].a,d)/den; if(u>0&&u<1&&v>=-1e-9&&v<=1+1e-9)t.push_back(u);}
      std::sort(t.begin(),t.end()); double len=glm::length(d); M nn=M{-d.y,d.x}/len*1e-5;
      for(size_t k=0;k+1<t.size();k++) if((t[k+1]-t[k])*len>1e-6){ M m=all[i].a+d*((t[k]+t[k+1])/2); if(blocked(m+nn)!=blocked(m-nn)) e.push_back({all[i].a+d*t[k],all[i].a+d*t[k+1]}); } }
    n=int(std::ceil(2*h/cell))+2; bin.resize(n*n);
    for(int y=0;y<n;y++)for(int x=0;x<n;x++){M c{(x-0.5)*cell-h,(y-0.5)*cell-h}; for(size_t i=0;i<e.size();i++) if(ds(c,e[i])<0.5+cell*0.71+0.02) bin[y*n+x].push_back(int(i));}
    // gaps: corner that sticks out to a locally nearest obstacle spot it sees
    auto same=[](M a,M b){return glm::length(a-b)<2e-3;};
    std::vector<M> ends; for(auto&s:e){ends.push_back(s.a);ends.push_back(s.b);}
    std::vector<M> cs; for(auto p:ends){bool k=false;for(auto&c:cs)k|=same(c,p);if(!k)cs.push_back(p);}
    auto dirs=[&](M p){std::vector<M> o;for(auto&s:e){if(same(s.a,p))o.push_back(glm::normalize(s.b-s.a));else if(same(s.b,p))o.push_back(glm::normalize(s.a-s.b));}return o;};
    for(auto c:cs){ auto dc=dirs(c);
      auto add=[&](M x){ double L=glm::length(x-c); if(L>=maxGap||L<2e-3)return; M u=(x-c)/L;
        // c sticks out: some free sector over 180 containing u
        double lo=-10,hi=10; for(auto&d:dc){double a=std::atan2(cr(u,d),glm::dot(u,d)); if(a>=-1e-9)hi=std::min(hi,a);  if(a<=1e-9)lo=std::max(lo,a);
          double a2=a>0?a-2*std::numbers::pi:a+2*std::numbers::pi; if(a2>=0)hi=std::min(hi,a2);else lo=std::max(lo,a2);}
        if(hi-lo<std::numbers::pi+1e-3) return;
        for(double f:{0.02,0.2,0.5,0.8,0.98}) if(blocked(c+u*(L*f)))return;
        for(auto&s:e){ M w2=s.b-s.a; double den=cr(u,w2); if(std::abs(den)<1e-12)continue; double t=cr(s.a-c,w2)/den, v=cr(s.a-c,u)/den; if(t>2e-3&&t<L-2e-3&&v>0&&v<1)return;}
        gaps.push_back({c,x}); };
      for(auto&s:e){ M x=nearOn(c,s); if(!same(x,s.a)&&!same(x,s.b)) add(x);}
      for(auto x:cs){ if(same(x,c))continue; M u=c-x; bool local=true; for(auto&d:dirs(x)) if(glm::dot(u,d)>1e-9)local=false; if(local)add(x);} }
  }
  double clear(M p)const{ int x=int((p.x+w.half)/cell+1),y=int((p.y+w.half)/cell+1); if(x<0||y<0||x>=n||y>=n)return 0; double b2=0.5; for(int i:bin[y*n+x])b2=std::min(b2,ds(p,e[i])); return b2;}
};
struct Grid{ double step; int n; std::vector<float> c; std::vector<int> lo,hi; double h;
  int at(M p)const{int x=(int)std::lround((p.x+h)/step),y=(int)std::lround((p.y+h)/step);return y*n+x;}
  M pos(int i)const{return {(i%n)*step-h,(i/n)*step-h};}
  std::vector<int> label(double r)const{ std::vector<int> l(c.size(),-1);int k=0;std::vector<int> st;for(size_t s=0;s<c.size();s++)if(l[s]<0&&c[s]>=r){l[s]=k;st.push_back((int)s);while(!st.empty()){int i=st.back();st.pop_back();for(int dy=-1;dy<=1;dy++)for(int dx=-1;dx<=1;dx++){int x=i%n+dx,y=i/n+dy;if(x<0||y<0||x>=n||y>=n)continue;int j=y*n+x;if(l[j]<0&&c[j]>=r){l[j]=k;st.push_back(j);}}}k++;}return l;}
};
static World make(const std::string&kind,std::mt19937_64&g){
  World w; auto rect=[&](M m,double ang,double a,double b){M u{std::cos(ang)*a,std::sin(ang)*a},v{-std::sin(ang)*b,std::cos(ang)*b};return std::vector<M>{m-u-v,m+u-v,m+u+v,m-u+v};};
  if(kind=="crowd"){ w.half=6; int k=18+int(g()%28); for(int i=2;i<2+k;i++){double a=between(g,0.2,1.8),b=between(g,0.05,0.25);bool wall=i%3!=0;w.rings.push_back({rect({between(g,-6,6),between(g,-6,6)},between(g,0,6.3),a,b),4*a*b,true,wall?i:-i});if(wall)w.walls.push_back(i);} }
  else if(kind=="base"){ w.half=8; double turn=between(g,0,6.3); auto T=[&](double x,double y){return M{std::cos(turn)*x-std::sin(turn)*y,std::sin(turn)*x+std::cos(turn)*y};};
    int id=2,op=100; auto box=[&](double x0,double y0,double x1,double y1,std::int64_t i,std::int64_t o=-1){w.rings.push_back({{T(x0,y0),T(x1,y0),T(x1,y1),T(x0,y1)},(x1-x0)*(y1-y0)*(o>=0?0.001:1),true,i,o});};
    // 2x2 rooms about 4 by 3.5 m, walls .2, doors .9
    double xs[3]={-4.5,between(g,-1,1),4.5},ys[3]={-4,between(g,-1,1),4};
    auto wall=[&](bool ver,double at,double from,double to){ // spans between junctions
      int me=id++; w.walls.push_back(me); double d=from+between(g,0.3,to-from-1.2); bool door=g()%4!=0;
      auto put=[&](double a,double b2,std::int64_t o){ if(ver)box(at-0.1,a,at+0.1,b2,me,o); else box(a,at-0.1,b2,at+0.1,me,o);};
      if(!door)put(from-0.1,to+0.1,-1); else {put(from-0.1,d,-1);put(d,d+0.9,op);put(d+0.9,to+0.1,-1); w.doors.push_back(op);
        nav::DoorPortalOn<M> p; p.openingId=op; p.a=ver?T(at,d):T(d,at); p.b=ver?T(at,d+0.9):T(d+0.9,at); p.clearWidthMm=900; (void)p; op++;} };
    for(int i=0;i<3;i++)for(int j=0;j<2;j++){wall(true,xs[i],ys[j],ys[j+1]);wall(false,ys[i],xs[j],xs[j+1]);}
    int f=8+int(g()%8); for(int i=0;i<f;i++){double x=between(g,-7,7),y=between(g,-7,7);double a=between(g,0.15,0.6),b2=between(g,0.15,0.4);box(x-a,y-b2,x+a,y+b2,-(200+i));}
  } else if(kind=="forest"){ w.half=12; int k=90; std::vector<std::pair<M,double>> t; for(int i=0;i<k*3&&(int)t.size()<k;i++){M m{between(g,-12,12),between(g,-12,12)};double r=between(g,0.12,0.4);bool ok=true;for(auto&o:t)ok=ok&&glm::length(o.first-m)>r+o.second+0.05;if(!ok)continue;t.push_back({m,r});std::vector<M> c;double a0=between(g,0,1);for(int q=0;q<8;q++)c.push_back(m+M{std::cos(a0+q*0.7853981633974483),std::sin(a0+q*0.7853981633974483)}*r);w.rings.push_back({c,3*r*r,true,-(2+i)});} }
  else { w.half=15; for(int i=0;i<4;i++){double a=between(g,0.3,1.5);w.rings.push_back({rect({between(g,-14,14),between(g,-14,14)},between(g,0,6.3),a,a),4*a*a,true,-(2+i)});} }
  return w; }
int main(int c,char**v){ std::string kind=v[1];int s0=atoi(v[2]),s1=atoi(v[3]);FILE*out=fopen(v[4],"w");int verbose=c>5?atoi(v[5]):0;
  bool tight=getenv("TIGHT")!=nullptr; bool measure=getenv("NOTRUTH")!=nullptr;
  long routes=0,wrong=0,refuseWrong=0,found=0,refused=0,skipped=0,tightN=0,tWrong=0,tRef=0,badLen=0,wrongBelief[3]={0,0,0},refBelief[3]={0,0,0},same2=0; double narrowest=9; long under=0; long nodes=0,touch=0,reads=0,looks=0,work=0; double cost=0;
  for(int seed=s0;seed<s1;seed++){ std::mt19937_64 g(seed*7919ull+13); auto ps=planets(); const Planet&pl=ps[seed%ps.size()]; const Spot sp=kSpots[(seed/ps.size())%kSpots.size()]; Frame fr(pl,placeAtLatitudeLongitude(pl,sp.latitude,sp.longitude));
    World w=make(kind,g); PatchEdits ed; auto toR=[&](const std::vector<M>&r){std::vector<Place> o;for(auto p:r)o.push_back(fr.toPlace(p));return o;};
    double h=w.half; NavOutline gr{.ring=toR({{-h,-h},{h,-h},{h,h},{-h,h}}),.blocked=false,.provenanceId=1};ed.adds.push_back(gr);
    for(auto&r:w.rings){for(auto&p:r.c)p=fr.toMeters(fr.toPlace(p));NavOutline o{.ring=toR(r.c),.blocked=true,.provenanceId=r.id};if(r.opening>=0)o.openingId=r.opening;ed.adds.push_back(o);}
    PatchableMesh mesh(pl);mesh.applyPatch(ed);mesh.refreshWidths(); auto view=mesh.view();
    for(int bi=0;bi<3;bi++){ Belief b; b.truth=bi==0; if(bi>0){for(auto x:w.walls)if(bi==2||g()%2)b.seg.insert(x);for(auto x:w.doors)if(bi==2||g()%2)b.open.insert(x);} if(bi>0&&w.walls.empty())continue; if(measure&&bi==1)continue;
      nav::BeliefFilter bf; if(!b.truth){bf.knownSegments=&b.seg;bf.knownOpenings=&b.open;}
      for(double R:{0.3,0.15}){ if(measure&&R<0.2)continue; const double tol=0.012; 
        std::optional<Truth> T; Grid G; std::vector<int> lo,hi; std::vector<Seg> gaps;
        if(!measure){ T.emplace(w,b,2*R-0.003); G.step=0.02;G.h=h;G.n=int(std::lround(2*h/G.step))+1;G.c.resize(size_t(G.n)*G.n);
          for(size_t i=0;i<G.c.size();i++){M p=G.pos((int)i);float cl=(float)T->clear(p);G.c[i]=cl;}
          for(size_t i=0;i<G.c.size();i++) if(G.c[i]>=R-tol&&T->blocked(G.pos((int)i)))G.c[i]=-1;
          lo=G.label(R+tol);hi=G.label(R-tol);}
        for(int k=0;k<30;k++){ M s{between(g,-h,h),between(g,-h,h)},t{between(g,-h,h),between(g,-h,h)};
          Place ps2=fr.toPlace(s),pt=fr.toPlace(t); s=fr.toMeters(ps2);t=fr.toMeters(pt);
          if(measure){ auto r=pathThrough(view,ps2,pt,(std::int64_t)std::lround(R*1000),bf); if(!r.reachable)continue; found++; nodes+=r.nodesExpanded;reads+=r.clearanceReads;looks+=r.clearanceLookups;work+=r.work;cost+=r.cost;
            SearchState ss(SearchArgs{.start=ps2,.goals={pt},.agentRadiusMm=(std::int64_t)std::lround(R*1000),.belief=nav::copyBelief(bf),.goalSidePhase=0});ss.step(view,nav::kRunToEnd);touch+=ss.touchedTriangles().size();continue;}
          if(T->blocked(s)||T->blocked(t))continue; double cs=T->clear(s),ct=T->clear(t); if(ct<R+0.03)continue; int ig=G.at(t); if(lo[ig]<0)continue;
          bool isTight=cs<R-0.02; if(!isTight&&cs<R+0.03)continue; if(isTight!=tight)continue;
          int sLo=-1,sHi=-1; 
          if(!isTight){sLo=lo[G.at(s)];sHi=hi[G.at(s)];if(sLo<0)continue;}
          else { // walk out: flood over free grid not crossing a gap; else nearest
            auto walk=[&](bool shut,int&L,int&H,double&second){ std::vector<float> d(G.c.size(),1e9f);using Q=std::pair<float,int>;std::priority_queue<Q,std::vector<Q>,std::greater<Q>>q; 
              auto free=[&](M a,M bb){ for(auto&x:T->e){M w1=bb-a,w2=x.b-x.a;double den=cr(w1,w2);if(std::abs(den)<1e-15)continue;double u=cr(x.a-a,w2)/den,vv=cr(x.a-a,w1)/den;if(u>=0&&u<=1&&vv>=0&&vv<=1)return false;} if(shut)for(auto&x:T->gaps){M w1=bb-a,w2=x.b-x.a;double den=cr(w1,w2);if(std::abs(den)<1e-15)continue;double u=cr(x.a-a,w2)/den,vv=cr(x.a-a,w1)/den;if(u>=0&&u<=1&&vv>=0&&vv<=1)return false;} return true;};
              int i0=G.at(s);for(int dy=-2;dy<=2;dy++)for(int dx=-2;dx<=2;dx++){int j=i0+dy*G.n+dx;if(j<0||j>=(int)G.c.size())continue;M p=G.pos(j);if(std::abs(p.x)>=h||std::abs(p.y)>=h)continue;if(free(s,p)){d[j]=(float)glm::length(p-s);q.push({d[j],j});}}
              L=H=-1;second=1e9;double first=0;int pops=0; while(!q.empty()&&pops++<60000){auto[dd,i]=q.top();q.pop();if(dd>d[i])continue;if(G.c[i]>=R+tol){ if(L<0){L=lo[i];H=hi[i];first=dd;if(shut)return;}else if(lo[i]!=L){second=dd-first;return;} continue;} if(L>=0&&dd>first+0.5)return;
                for(int dy=-1;dy<=1;dy++)for(int dx=-1;dx<=1;dx++){int x=i%G.n+dx,y=i/G.n+dy;if(x<0||y<0||x>=G.n||y>=G.n)continue;int j=y*G.n+x;float nd=dd+(float)(G.step*std::sqrt(double(dx*dx+dy*dy)));if(nd<d[j]&&free(G.pos(i),G.pos(j))){d[j]=nd;q.push({nd,j});}}}};
            double second; bool nearGap=false; for(auto&x:T->gaps) if(ds(s,x)<0.03)nearGap=true; walk(true,sLo,sHi,second); if(sLo>=0&&nearGap){skipped++;continue;} if(sLo<0){walk(false,sLo,sHi,second); if(second<0.12||sLo<0){skipped++;continue;}} }
          routes++; auto r=pathThrough(view,ps2,pt,(std::int64_t)std::lround(R*1000),bf);
          nodes+=r.nodesExpanded;reads+=r.clearanceReads;looks+=r.clearanceLookups;work+=r.work;
          bool must=sLo==lo[ig]; bool may=sHi==hi[ig];
          int verdict=0; double nar=9;
          if(r.reachable){found++; std::vector<M> pts;for(auto&p:r.points)pts.push_back(fr.toMeters(p)); if(pts.size()){pts[0]=s;pts.back()=t;}
            double len=0;for(size_t i=1;i<pts.size();i++)len+=glm::length(pts[i]-pts[i-1]); if(std::abs(len*1000-r.cost)>6)badLen++;
            if(!isTight)for(auto&x:T->gaps){int n=0;for(size_t i=1;i<pts.size();i++){double a=cr(x.b-x.a,pts[i-1]-x.a),bb=cr(x.b-x.a,pts[i]-x.a);if((a>0)==(bb>0))continue;double p=cr(pts[i]-pts[i-1],x.a-pts[i-1]),q=cr(pts[i]-pts[i-1],x.b-pts[i-1]);if((p>0)!=(q>0))n++;}
              if(n&1){verdict=1;nar=std::min(nar,glm::length(x.b-x.a));}}
            if(!may)verdict=1; if(verdict){ (isTight?tWrong:wrong)++;wrongBelief[bi]++;narrowest=std::min(narrowest,nar);} }
          else {refused++; if(must){verdict=2;(isTight?tRef:refuseWrong)++;refBelief[bi]++;}}
          fprintf(out,"%d %d %g %d v%d %d %.1f %lld %.3f\n",seed,bi,R,k,verdict,(int)r.reachable,r.cost,(long long)r.nodesExpanded,nar);
          if(verdict&&verbose){printf("seed %d belief %d R %g k %d verdict %d nar %.3f may %d must %d s %.3f,%.3f t %.3f,%.3f cost %.0f\n",seed,bi,R,k,verdict,nar,may,must,s.x,s.y,t.x,t.y,r.cost); for(auto&p:r.points){M m=fr.toMeters(p);printf("  %.3f,%.3f",m.x,m.y);}printf("\n");}
        } } } }
  fclose(out); printf("%s tight %d: routes %ld found %ld refused %ld skipped %ld | wrong %ld (t%ld p%ld a%ld) narrowest %.3f | wrongly refused %ld (t%ld p%ld a%ld) | tight wrong %ld refused %ld | len %ld | nodes %ld touched %ld reads %ld lookups %ld work %ld cost %.0f\n",kind.c_str(),tight,routes,found,refused,skipped,wrong,wrongBelief[0],wrongBelief[1],wrongBelief[2],narrowest,refuseWrong,refBelief[0],refBelief[1],refBelief[2],tWrong,tRef,badLen,nodes,touch,reads,looks,work,cost); }
