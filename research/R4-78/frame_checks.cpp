#include "FrameProgram.hpp"
#include <cassert>
#include <iostream>

namespace lp=chlorium::research::liveprogram;
using Row=lp::Row;
using History=chlorium::research::rotationtrace::History;

History ordered(std::span<const Row> rows){
    History history;
    for(const auto& row:rows)assert(history.appendChronological(row));
    return history;
}

int main(){
    std::vector<Row> source(2);
    for(unsigned i=0;i<2;++i){auto& r=source[i];r.address=0x10000;r.uid=7;r.frame=i+1;r.closed=1;r.controls=0x1f80;r.before.position[0]=1.+double(i)*.25;r.after=r.before;r.after.position[0]+=.25;r.command.delta[0]=.25;}
    auto rows=ordered(source);
    auto roster=lp::seed(rows,1);assert(roster.keys.size()==1);
    std::vector<unsigned char> disabled(1,0);auto one=lp::compile(rows,1,roster,roster.initial,disabled);assert(one.commands.size()==1 && one.indices.size()==1 && !disabled[0]);
    auto two=lp::compile(rows,2,roster,one.expected,disabled);assert(two.expected[0].position[0]==1.5 && !disabled[0]);

    auto wrongSource=source;wrongSource[1].before.position[0]+=1;auto rejected=lp::compile(ordered(wrongSource),2,roster,one.expected,disabled);assert(disabled[0] && rejected.commands.empty() && rejected.ranges[0][1]==0);
    disabled[0]=0;wrongSource=source;wrongSource[1].command.control[1]=3;rejected=lp::compile(ordered(wrongSource),2,roster,one.expected,disabled);assert(disabled[0] && rejected.commands.empty());
    auto duplicate=roster;duplicate.keys.push_back(duplicate.keys[0]);duplicate.initial.push_back(duplicate.initial[0]);std::vector<unsigned char> duplicateDisabled(2,0);bool failed=false;try{lp::compile(rows,1,duplicate,duplicate.initial,duplicateDisabled);}catch(const std::invalid_argument&){failed=true;}assert(failed);

    History empty;assert(lp::rowsForFrame(empty,4).empty());
    History history;Row h{};h.frame=3;h.uid=30;assert(history.appendChronological(h));h.uid=31;assert(history.appendChronological(h));h.frame=5;h.uid=50;assert(history.appendChronological(h));h.frame=8;h.uid=80;assert(history.appendChronological(h));
    assert(lp::rowsForFrame(history,2).empty());assert(lp::rowsForFrame(history,4).empty());assert(lp::rowsForFrame(history,6).empty());assert(lp::rowsForFrame(history,9).empty());
    auto at3=lp::rowsForFrame(history,3);assert(at3.size()==2 && at3[0].uid==30 && at3[1].uid==31);
    auto same=lp::rowsForFrame(history,3);assert(same.size()==2 && same[0].uid==30 && same[1].uid==31);
    auto next3=lp::rowsForFrame(history,3);auto next4=lp::rowsForFrame(history,4);auto next5=lp::rowsForFrame(history,5);assert(next3.size()==2 && next4.empty() && next5.size()==1 && next5[0].uid==50);
    auto at8=lp::rowsForFrame(history,8);assert(at8.size()==1 && at8[0].uid==80);assert(lp::rowsForFrame(history,3)[0].uid==30);
    h.frame=4;assert(!history.appendChronological(h));assert(history[history.size()-1].frame==8);
    lp::State after{};after.position[0]=3.5;assert(history.close(0,after));assert(history[0].frame==3 && history[0].closed && history[0].after.position[0]==3.5);assert(!history.close(0,after));

    History largeHistory=rows;for(unsigned frame=3;frame<50003;++frame){auto row=source[1];row.frame=frame;assert(largeHistory.appendChronological(row));}
    assert(lp::rowsForFrame(largeHistory,2).size()==1);assert(lp::rowsForFrame(largeHistory,25000).size()==1);assert(lp::rowsForFrame(largeHistory,50003).empty());
    std::vector<unsigned char> historyDisabled(1,0);auto sliced=lp::compile(largeHistory,2,roster,one.expected,historyDisabled);assert(sliced.commands.size()==two.commands.size() && !std::memcmp(sliced.commands.data(),two.commands.data(),two.commands.size()*sizeof(lp::Command)) && sliced.indices==two.indices && sliced.expected[0].position[0]==two.expected[0].position[0]);

    std::vector<Row> repeatedSource{source[0],source[0]};repeatedSource[1].before=repeatedSource[0].after;repeatedSource[1].after=repeatedSource[1].before;repeatedSource[1].after.position[0]+=.25;std::vector<unsigned char> repeatedDisabled(1,0);auto doubled=lp::compile(ordered(repeatedSource),1,roster,roster.initial,repeatedDisabled);assert(doubled.commands.size()==1 && doubled.indices==std::vector<unsigned>({0,0}) && !repeatedDisabled[0]);
    std::vector<Row> overflow(8193,source[0]);for(unsigned i=0;i<overflow.size();++i){overflow[i].before.position[0]=1.+double(i)*.25;overflow[i].after.position[0]=1.+double(i+1)*.25;overflow[i].command.control[0]=i;}
    std::vector<unsigned char> overflowDisabled(1,0);failed=false;try{lp::compile(ordered(overflow),1,roster,roster.initial,overflowDisabled);}catch(const std::invalid_argument&){failed=true;}assert(failed);
    std::cout<<"PASS sorted history bounds, stable duplicates, query order, append rejection and frame compilation\n";
}
