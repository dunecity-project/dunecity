// A deliberately small, bounded JSON value/parser for the agent seat's bridge transport and for
// the harness's --json replies the AI Models screen reads. JSON numbers are finite; integer
// arguments are checked before conversion. Duplicate keys are rejected.
#pragma once

#include <climits>
#include <cmath>
#include <cctype>
#include <cstddef>
#include <cstdio>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace AgentSeat {
struct Json {
    using Array = std::vector<Json>;
    using Object = std::map<std::string, Json>;
    std::variant<std::nullptr_t, bool, double, std::string, Array, Object> value = nullptr;
    Json() = default;
    Json(bool v):value(v) {}
    Json(int v):value(double(v)) {}
    Json(unsigned v):value(double(v)) {}
    Json(double v):value(v) {}
    Json(const char* v):value(std::string(v)) {}
    Json(std::string v):value(std::move(v)) {}
    Json(Array v):value(std::move(v)) {}
    Json(Object v):value(std::move(v)) {}
    static Json object() { return Object{}; }
    static Json array() { return Array{}; }
    Json& operator[](const std::string& key) { return std::get<Object>(value)[key]; }
    const Json& at(const std::string& key) const {
        if(!std::holds_alternative<Object>(value)) throw std::runtime_error("expected object");
        auto it=std::get<Object>(value).find(key);
        if(it==std::get<Object>(value).end()) throw std::runtime_error("missing field: "+key);
        return it->second;
    }
    bool has(const std::string& key) const {
        return std::holds_alternative<Object>(value) && std::get<Object>(value).count(key);
    }
    std::string text() const {
        if(!std::holds_alternative<std::string>(value)) throw std::runtime_error("expected string");
        return std::get<std::string>(value);
    }
    int integer() const {
        if(!std::holds_alternative<double>(value)) throw std::runtime_error("expected integer");
        double d=std::get<double>(value);
        if(d<INT_MIN || d>INT_MAX || std::floor(d)!=d) throw std::runtime_error("integer out of range");
        return int(d);
    }
    const Array& items() const {
        if(!std::holds_alternative<Array>(value)) throw std::runtime_error("expected array");
        return std::get<Array>(value);
    }
    void push(Json v) { std::get<Array>(value).push_back(std::move(v)); }
    std::string dump() const {
        if(std::holds_alternative<std::nullptr_t>(value)) return "null";
        if(auto p=std::get_if<bool>(&value)) return *p ? "true" : "false";
        if(auto p=std::get_if<double>(&value)) { std::ostringstream s; s.precision(12); s<<*p; return s.str(); }
        if(auto p=std::get_if<std::string>(&value)) {
            std::string s="\"";
            for(unsigned char c:*p) {
                if(c=='"' || c=='\\') { s+='\\'; s+=char(c); }
                else if(c<32) { char b[7]; std::snprintf(b,sizeof(b),"\\u%04x",c); s+=b; }
                else s+=char(c);
            }
            return s+'"';
        }
        std::string s;
        if(auto p=std::get_if<Array>(&value)) {
            s="["; for(const auto& v:*p) { if(s.size()>1) s+=','; s+=v.dump(); } return s+']';
        }
        s="{"; for(const auto& kv:std::get<Object>(value)) {
            if(s.size()>1) s+=','; s+=Json(kv.first).dump()+':'+kv.second.dump();
        }
        return s+'}';
    }
    struct Parser {
        const std::string& s; size_t pos=0;
        [[noreturn]] void fail() const { throw std::runtime_error("invalid JSON at byte "+std::to_string(pos)); }
        void space() { while(pos<s.size() && (s[pos]==' ' || s[pos]=='\t' || s[pos]=='\r' || s[pos]=='\n')) ++pos; }
        bool take(char c) { space(); if(pos<s.size() && s[pos]==c) { ++pos; return true; } return false; }
        unsigned hex() {
            unsigned v=0; for(int i=0;i<4;++i) {
                if(pos>=s.size() || !std::isxdigit(static_cast<unsigned char>(s[pos]))) fail();
                char c=s[pos++]; v=v*16+(c<='9' ? c-'0' : std::tolower(c)-'a'+10);
            } return v;
        }
        std::string string() {
            if(!take('"')) fail(); std::string out;
            while(pos<s.size()) {
                unsigned char c=s[pos++]; if(c=='"') return out; if(c<32) fail();
                if(c!='\\') { out+=char(c); continue; }
                if(pos==s.size()) fail(); c=s[pos++];
                switch(c) {
                    case '"': case '\\': case '/':out+=char(c);break;
                    case 'b':out+='\b';break; case 'f':out+='\f';break; case 'n':out+='\n';break;
                    case 'r':out+='\r';break; case 't':out+='\t';break;
                    case 'u': {
                        unsigned v=hex();
                        if(v>=0xd800 && v<=0xdbff) {
                            if(pos+2>s.size() || s[pos++]!='\\' || s[pos++]!='u') fail();
                            unsigned low=hex(); if(low<0xdc00 || low>0xdfff) fail();
                            v=0x10000+((v-0xd800)<<10)+(low-0xdc00);
                        } else if(v>=0xdc00 && v<=0xdfff) fail();
                        if(v<128) out+=char(v);
                        else if(v<2048) { out+=char(0xc0|(v>>6)); out+=char(0x80|(v&63)); }
                        else if(v<65536) { out+=char(0xe0|(v>>12)); out+=char(0x80|((v>>6)&63)); out+=char(0x80|(v&63)); }
                        else { out+=char(0xf0|(v>>18)); out+=char(0x80|((v>>12)&63)); out+=char(0x80|((v>>6)&63)); out+=char(0x80|(v&63)); }
                        break;
                    }
                    default:fail();
                }
            } fail();
        }
        Json parse(int depth=0) {
            space(); if(depth>12 || pos==s.size()) fail();
            if(s[pos]=='"') return string();
            if(take('{')) {
                Json out=Json::object(); if(take('}')) return out;
                do { auto k=string(); if(!take(':') || out.has(k)) fail(); out[k]=parse(depth+1); } while(take(','));
                if(!take('}')) fail(); return out;
            }
            if(take('[')) {
                Json out=Json::array(); if(take(']')) return out;
                do { out.push(parse(depth+1)); } while(take(',')); if(!take(']')) fail(); return out;
            }
            for(const auto& kv:std::vector<std::pair<std::string,Json>>{{"true",true},{"false",false},{"null",Json()}})
                if(s.compare(pos,kv.first.size(),kv.first)==0) { pos+=kv.first.size(); return kv.second; }
            size_t begin=pos; if(s[pos]=='-') ++pos; if(pos==s.size()) fail();
            if(s[pos]=='0') ++pos;
            else { if(s[pos]<'1' || s[pos]>'9') fail(); while(pos<s.size() && std::isdigit(static_cast<unsigned char>(s[pos]))) ++pos; }
            if(pos<s.size() && s[pos]=='.') { ++pos; size_t b=pos; while(pos<s.size() && std::isdigit(static_cast<unsigned char>(s[pos]))) ++pos; if(b==pos) fail(); }
            if(pos<s.size() && (s[pos]=='e' || s[pos]=='E')) { ++pos; if(pos<s.size() && (s[pos]=='+' || s[pos]=='-')) ++pos; size_t b=pos; while(pos<s.size() && std::isdigit(static_cast<unsigned char>(s[pos]))) ++pos; if(b==pos) fail(); }
            double number=std::stod(s.substr(begin,pos-begin)); if(!std::isfinite(number)) fail(); return number;
        }
    };
    static Json parse(const std::string& line) {
        Parser p{line}; auto result=p.parse(); p.space(); if(p.pos!=line.size()) p.fail(); return result;
    }
};

} // namespace AgentSeat
