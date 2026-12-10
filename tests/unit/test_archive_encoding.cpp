#include <gtest/gtest.h>
#include <array>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include "am/foundation/text_encoding.hpp"

namespace {
using namespace am::text;
std::span<const std::uint8_t> raw(std::string_view s) {
  return {reinterpret_cast<const std::uint8_t*>(s.data()),s.size()};
}
std::string unhex(std::string_view hex) {
  std::string out;
  for(std::size_t i=0;i<hex.size();i+=2)out.push_back(static_cast<char>(std::stoul(std::string(hex.substr(i,2)),nullptr,16)));
  return out;
}
}
TEST(ArchiveEncoding, AllMicrosoftCodesStrictAndRoundTrip) {
  RecordProperty("req","K-6|SC-4|ADR-0041");
  for(const auto cp:{Codepage::cp932,Codepage::gbk,Codepage::cp949}) {
    const auto file=cp==Codepage::cp932?"CP932.TXT":cp==Codepage::gbk?"CP936.TXT":"CP949.TXT";
    std::ifstream input(std::string(AM_CODEPAGE_INPUT)+"/"+file);
    ASSERT_TRUE(input);
    std::map<unsigned,unsigned> expected;
    for(std::string line;std::getline(input,line);) {
      line=line.substr(0,line.find('#'));std::istringstream fields(line);
      std::string a,b;if(fields>>a>>b)expected.emplace(std::stoul(a,nullptr,16),std::stoul(b,nullptr,16));
    }
    std::size_t tested=0;
    for(unsigned code=0;code<=65535;++code) {
      if(code>255 && expected.contains(code>>8))continue; // Two defined single codes, not a double code.
      std::string bytes;if(code>255)bytes.push_back(static_cast<char>(code>>8));bytes.push_back(static_cast<char>(code&255));
      std::string decoded;const bool valid=decode_strict(raw(bytes),cp,decoded);
      ASSERT_EQ(valid,expected.contains(code))<<file<<" code "<<code;
      if(!valid)continue;
      std::string encoded,again;
      ASSERT_TRUE(encode(decoded,cp,encoded));ASSERT_TRUE(decode_strict(raw(encoded),cp,again));ASSERT_EQ(again,decoded);
      // Compare against the independent source scalar, including duplicate mappings.
      const auto scalar=expected.at(code);
      std::string utf8;
      if(scalar<128)utf8+=static_cast<char>(scalar);
      else if(scalar<2048) {utf8+=static_cast<char>(0xc0|(scalar>>6));utf8+=static_cast<char>(0x80|(scalar&63));}
      else {utf8+=static_cast<char>(0xe0|(scalar>>12));utf8+=static_cast<char>(0x80|((scalar>>6)&63));utf8+=static_cast<char>(0x80|(scalar&63));}
      ASSERT_EQ(decoded,utf8);++tested;
    }
    EXPECT_EQ(tested,expected.size());
    std::string out;
    EXPECT_FALSE(decode_strict(raw(std::string(1,'\x81')),cp,out));
  }
  std::string out;EXPECT_FALSE(decode_strict(raw(std::string(1,'\x98')),Codepage::cp1251,out));
}
TEST(ArchiveEncoding, TrainingAndHeldOutHaveNoWrongAutomaticDecisions) {
  RecordProperty("req","K-6|SC-4|ADR-0041");
  struct Case {Codepage cp;std::vector<std::string> bytes,text;};
  std::map<std::string,Case> cases;
  std::ifstream input(std::string(AM_ENCODING_FIXTURES)+"/corpus.tsv");ASSERT_TRUE(input);
  for(std::string line;std::getline(input,line);) {
    if(line.empty() || line[0]=='#')continue;
    std::istringstream fields(line);std::string key,cp,bytes,text;
    ASSERT_TRUE(static_cast<bool>(fields>>key>>cp>>bytes>>text));
    auto& c=cases[key];c.cp=*codepage_from_name(cp);c.bytes.push_back(unhex(bytes));c.text.push_back(unhex(text));
  }
  std::map<std::string,std::pair<unsigned,unsigned>> counts;
  for(const auto& [key,c]:cases) {
    std::vector<std::span<const std::uint8_t>> names;
    for(const auto& b:c.bytes)names.push_back(raw(b));
    const auto guess=guess_archive_encoding(names);
    const auto group=key.substr(0,key.find('/',key.find('/')+1));auto& count=counts[group];++count.second;
    if(guess.ask) {++count.first;continue;}
    ASSERT_TRUE(guess.chosen)<<key;
    for(std::size_t i=0;i<c.bytes.size();++i) {
      std::string decoded;ASSERT_TRUE(decode_strict(raw(c.bytes[i]),*guess.chosen,decoded));
      EXPECT_EQ(decoded,c.text[i])<<key<<" chosen "<<codepage_name(*guess.chosen)<<" margin "<<guess.margin;
    }
  }
  EXPECT_EQ(cases.size(),352u);
  for(const auto& [group,count]:counts)std::cout<<"T-048 "<<group<<": ask "<<count.first<<"/"<<count.second<<", wrong checked against generator text\n";
}
TEST(ArchiveEncoding, SingleNameAsksAndUtf8VotesAreArchiveWide) {
  RecordProperty("req","K-6|SC-4|ADR-0041");
  std::string one,two;ASSERT_TRUE(encode("ёлка.stl",Codepage::cp866,one));ASSERT_TRUE(encode("Голова.stl",Codepage::cp866,two));
  ASSERT_TRUE(is_valid_utf8(raw(one)));
  const std::array names{raw(one),raw(two)};
  const auto g=guess_archive_encoding(names);
  EXPECT_FALSE(g.exact);EXPECT_EQ(g.chosen,Codepage::cp866);
  const std::array single{raw(two)};EXPECT_TRUE(guess_archive_encoding(single).ask);
  const std::array utf8{raw("Модель.stl"),raw("模型.stl")};
  EXPECT_TRUE(guess_archive_encoding(utf8).exact);
  const std::array cafe{raw("Caf\x82.stl"),raw("Se\xa4orita.stl")};
  const auto west=guess_archive_encoding(cafe);EXPECT_NE(west.chosen,Codepage::cp866);
}
