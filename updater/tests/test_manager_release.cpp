// SPDX-License-Identifier: MIT
#include "manager_policy.h"
#include <cassert>
#include <fstream>
#include <vector>

using namespace manager;
using Bytes=std::vector<uint8_t>;
Bytes read(const char *file) {
    std::ifstream input(file,std::ios::binary);
    assert(input);
    return Bytes(std::istreambuf_iterator<char>(input),{});
}

int main(int argc,char **argv) {
    assert(argc==4);
    Bytes ticket=read(argv[1]), image=read(argv[2]);
    k1_release release{};
    assert(k1_read_release(ticket.data(),ticket.size(),&release));
    std::wstring wanted=version(release);
    assert(std::string(wanted.begin(),wanted.end())==argv[3]);
    assert(k1_check_manager(&release,image.data(),image.size()));
    assert(!k1_read_release(ticket.data(),ticket.size()-1,&release));
    for (unsigned index : {0,8,16,32,63,64,319}) {
        ticket[index]^=1;
        assert(!k1_read_release(ticket.data(),ticket.size(),&release));
        ticket[index]^=1;
    }
    assert(!k1_check_manager(&release,image.data(),image.size()-1));
    image.back()^=1;
    assert(!k1_check_manager(&release,image.data(),image.size()));

    k1_release old{1,0,9,0,{}}, next{1,0,10,0,{}};
    assert(should_download(old,next,true,L"1.0.9"));
    assert(!should_download(old,next,true,L"1.0.10"));
    assert(should_download(old,next,false,L"1.0.10"));
    assert(should_download(next,next,false,L""));
    assert(!should_download(next,next,true,L""));
    assert(!should_download(next,old,false,L""));
    assert(!should_download(next,old,true,L""));
    assert(percent(0,0)==0 && percent(42,99)==42 && percent(999,1000)==99 && percent(1000,1000)==100);
    uint32_t pid=0;
    for (auto invalid : {L"",L"-1",L"1x",L"0",L" 2",L"4294967296",L"99999999999"})
        assert(!process_id(invalid,pid));
    assert(process_id(L"546",pid) && pid==546);
    assert(valid_id(L"0123456789abcdef0123456789abcdef"));
    assert(!valid_id(L"ab") && !valid_id(L"../3456789abcdef0123456789abcdef"));
}
