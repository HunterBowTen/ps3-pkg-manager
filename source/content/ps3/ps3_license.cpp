#include "content/ps3/ps3_license.h"
#include "content/ps3/ps3_keys.h"
#include "content/ps3/ps3_pkg.h"
#include "content/ps3/ps3_edat.h"
#include "content/ps3/ps3_license_signer.h"
#include "core/fs.h"
#include "core/log.h"
#include "core/text.h"
#include "net/http.h"
#include "core/i18n.h"
#include "net/client.h"
#include "net/url.h"
#include <algorithm>
#include <cstring>
#include <mutex>
#include <sys/types.h>

namespace store::license {
namespace {
const uint8_t* key(ps3keys::Id id) { return ps3keys::get(id); }

bool g_console_paths = false;
int digit(char c) {
    if (c >= '0' && c <= '9') return c-'0';
    if (c >= 'a' && c <= 'f') return c-'a'+10;
    if (c >= 'A' && c <= 'F') return c-'A'+10;
    return -1;
}
void put32(uint8_t* p, uint32_t v) {
    for (int i=0; i<4; ++i) p[i] = (uint8_t)(v >> (24-8*i));
}
uint32_t get32(const uint8_t* p) {
    return (uint32_t)p[0]<<24 | (uint32_t)p[1]<<16 | (uint32_t)p[2]<<8 | p[3];
}
std::string raw_rif_path(const std::string& path) {
    if (g_console_paths && lib::starts_with(path, "/dev_hdd0/home/")) return "/" + path;
    return path;
}
std::string rap_text(const Key& rap) {
    const char* hex = "0123456789abcdef";
    std::string out(32, '0');
    for (size_t i=0; i<rap.size(); ++i) {
        out[2*i] = hex[rap[i]>>4];
        out[2*i+1] = hex[rap[i]&15];
    }
    return out;
}
bool save(const std::string& path, const std::string& data, std::string& problem) {
    const std::string real = raw_rif_path(path);
    std::string old;
    if (lib::file_exists(real)) {
        if (!lib::read_file(real, old, 4096)) {
            problem = "Could not read the existing licence " + path + ". It was kept; try again.";
            return false;
        }
        if (old == data) return true;
        if (old.size() == data.size()) {
            problem = "An existing licence differs: " + path + ". It was kept.";
            return false;
        }
        LOG("licence: %s is %u bytes, not %u: an incomplete file, replaced", path.c_str(), (unsigned)old.size(),
            (unsigned)data.size());
        lib::remove_file(real);
    }
    if (real != path) {
        if (FILE* f = lib::open_file(real, "wb")) {
            const bool written = fwrite(data.data(), 1, data.size(), f) == data.size();
            fclose(f);
            std::string back;
            if (written && lib::read_file(real, back, 4096) && back == data) {
                LOG("licence: saved %s (real path)", path.c_str());
                return true;
            }
            lib::remove_file(real);
            LOG("licence: writing %s through the real path did not hold; trying the normal path", path.c_str());
        } else {
            LOG("licence: %s could not be opened through the real path; trying the normal path", path.c_str());
        }
    }
    if (lib::write_file_atomic(path, data)) return true;
    problem = "Could not save licence: " + path;
    return false;
}
}

bool rap_absent(const std::string& text) {
    const std::string value = lib::trim(text);
    return value.empty() || lib::iequals(value, "MISSING") || lib::iequals(value, "NOT REQUIRED");
}

bool rap_missing(const std::string& text) {
    return lib::iequals(lib::trim(text), "MISSING");
}

bool valid_content_id(const std::string& id) {
    if (id.size()!=36 || id[6]!='-' || id[16]!='_' || id[19]!='-') return false;
    for (size_t i=0; i<id.size(); ++i) {
        const char c=id[i];
        if (i==6 || i==16 || i==19) continue;
        if (!((c>='A' && c<='Z') || (c>='0' && c<='9') || c=='_')) return false;
    }
    return true;
}
bool decode_rap(const std::string& text, Key& rap) {
    const std::string value=lib::trim(text);
    if (value.size()!=32) return false;
    Key decoded{};
    for (int i=0; i<16; ++i) {
        const int a=digit(value[2*i]), b=digit(value[2*i+1]);
        if (a<0 || b<0) return false;
        decoded[i]=(uint8_t)((a<<4)|b);
    }
    rap=decoded;
    return true;
}
bool rap_to_key(const Key& rap, Key& out) {
    if (!ps3keys::have_all({ps3keys::Id::RapInit, ps3keys::Id::RapPbox, ps3keys::Id::RapE1, ps3keys::Id::RapE2})) return false;
    const uint8_t* pbox = key(ps3keys::Id::RapPbox);
    const uint8_t* e1 = key(ps3keys::Id::RapE1);
    const uint8_t* e2 = key(ps3keys::Id::RapE2);
    Key& key = out;
    ps3pkg::aes128_decrypt_block(store::license::key(ps3keys::Id::RapInit), rap.data(), key.data());
    for (int round=0; round<5; ++round) {
        for (int i=0; i<16; ++i) key[pbox[i]] ^= e1[pbox[i]];
        for (int i=15; i>=1; --i) key[pbox[i]] ^= key[pbox[i-1]];
        int borrow=0;
        for (int i=0; i<16; ++i) {
            const int p=pbox[i];
            const uint8_t k=(uint8_t)(key[p]-borrow);
            if (borrow!=1 || k!=0xFF) borrow=k<e2[p] ? 1 : 0;
            key[p]=(uint8_t)(k-e2[p]);
        }
    }
    return true;
}
namespace {
bool check_payload(const Item& item, const Key& rap, bool& checked) {
    checked = false;
    if (!g_console_paths) {
        (void)item; (void)rap;
        return true;
    }
    const std::vector<std::string> paths = {
        "/dev_hdd0/theme/"+item.content_id+".p3t.edat",
        "/dev_hdd0/game/"+item.title_id+"/USRDIR/ISO.BIN.EDAT",
        "/dev_hdd0/game/"+item.title_id+"/USRDIR/MINIS.EDAT"
    };
    Key key{};
    if (!rap_to_key(rap,key) || !ps3keys::npdrm_files()) return true;
    for (const auto& path : paths) {
        if (!lib::file_exists(path)) continue;
        ps3edat::Header header;
        std::string problem;
        FILE* file = lib::open_file(path);
        if (!file) continue;
        std::string head(0x100, '\0');
        const bool have_head = fread(&head[0], 1, head.size(), file) == head.size();
        if (!have_head || !ps3edat::read_header(head,header,problem) || header.content_id!=item.content_id ||
            header.license!=ps3edat::kLocal) {
            fclose(file);
            continue;
        }
        const ps3edat::Reader read = [file](uint64_t at,size_t size,uint8_t* out) {
            return fseeko(file,(off_t)at,SEEK_SET)==0 && fread(out,1,size,file)==size;
        };
        ps3edat::Opened edat;
        std::string block;
        const bool ok = edat.open(read,lib::file_size(path),lib::file_name(path),&key,problem) &&
                        edat.read_block(0,block,problem);
        fclose(file);
        if (!ok) return false;
        checked = true;
    }
    return true;
}
bool accept(Recovery& result,const Item& item,const Key& rap,const char* source) {
    bool checked = false;
    if (!check_payload(item,rap,checked)) {
        result.problem = N_("A matching licence was found, but its key did not pass the installed content's integrity check.");
        return false;
    }
    result.found = true;
    result.rap = rap;
    result.source = source;
    result.payload_checked = checked;
    return true;
}
bool record_recovery(const std::string& folder,const Item& item,const Recovery& recovered) {
    static std::mutex lock;
    std::lock_guard<std::mutex> guard(lock);
    const std::string path = lib::join_path(folder,"PKG_Manager-recovery.json");
    lib::Json records = lib::Json::object();
    std::string existing;
    if (lib::file_exists(path)) {
        bool ok = false;
        if (!lib::read_file(path,existing,1<<20)) return false;
        records = lib::Json::parse(existing,&ok);
        if (!ok || !records.is_object()) return false;
    }
    lib::Json entry = lib::Json::object();
    entry.set("label","PKG_Manager");
    entry.set("content_id",item.content_id);
    entry.set("source",recovered.source);
    entry.set("payload_check",recovered.payload_checked ? "EDAT integrity passed" : "not available");
    records.set(item.content_id,entry);
    return lib::write_file_atomic(path,records.dump());
}
}

Recovery recover_at(const Item& item,const std::vector<std::string>& rap_folders,const std::string& home) {
    Recovery result;
    if (!valid_content_id(item.content_id) || item.content_id.substr(7,9)!=item.title_id) {
        result.problem = N_("Licence recovery needs a valid matching content ID.");
        return result;
    }
    for (const auto& folder : rap_folders) {
        for (const char* extension : {".rap",".RAP"}) {
            std::string bytes;
            if (!lib::read_file(lib::join_path(folder,item.content_id+extension),bytes,16) || bytes.size()!=16) continue;
            Key rap{};
            memcpy(rap.data(),bytes.data(),16);
            if (accept(result,item,rap,N_("Existing RAP on console or USB"))) return result;
        }
        FILE* archive = lib::open_file(lib::join_path(folder,"rap.bin"));
        if (!archive) continue;
        uint8_t record[80];
        for (size_t i=0; i<(1u<<20) && fread(record,1,sizeof(record),archive)==sizeof(record); ++i) {
            if (get32(record)!=0xFAF0FAF0 || memcmp(record+16,item.content_id.data(),36)!=0) continue;
            Key rap{};
            memcpy(rap.data(),record+64,16);
            if (accept(result,item,rap,N_("Matching rap.bin record"))) {
                fclose(archive);
                return result;
            }
        }
        fclose(archive);
    }
    std::vector<lib::DirEntry> users;
    lib::list_dir(home,users,false);
    std::sort(users.begin(),users.end(),[](const auto& a,const auto& b){return a.name<b.name;});
    for (const auto& user : users) {
        if (!user.is_dir || user.name.size()!=8 || user.name.find_first_not_of("0123456789")!=std::string::npos) continue;
        const std::string folder = lib::join_path(lib::join_path(home,user.name),"exdata");
        for (const char* extension : {".rap",".RAP"}) {
            std::string bytes;
            if (!lib::read_file(folder+"/"+item.content_id+extension,bytes,16) || bytes.size()!=16) continue;
            Key rap{};
            memcpy(rap.data(),bytes.data(),16);
            if (accept(result,item,rap,N_("Existing RAP in a user profile"))) return result;
        }
    }
    const std::string& rap_url = item.details().rap_url;
    if (!rap_url.empty() &&
        lib::is_web_url(rap_url)) {
        lib::HttpRequest request = lib::make_request(lib::Fetch::Licence, rap_url);
        request.scoped_headers = configured_headers();
        const auto response = lib::http_request(request);
        if (response.ok() && lib::lower(response.content_type).find("html")==std::string::npos) {
            Key rap{};
            bool parsed = decode_rap(response.body,rap);
            if (!parsed && response.body.size()==16 && lib::lower(response.content_type).find("text/")==std::string::npos) {
                memcpy(rap.data(),response.body.data(),16);
                parsed = true;
            }
            if (parsed && accept(result,item,rap,N_("Separate RAP download supplied by list"))) return result;
        }
        result.problem = N_("The list's separate RAP download did not provide a usable matching key.");
    }
    return result;
}
bool make_rif(const Key& rap, const std::string& content_id, const std::string& act,
              const Key& idps, std::string& rif, std::string& problem) {
    rif.clear();
    problem.clear();
    if (!valid_content_id(content_id)) { problem=N_("Invalid licence content ID."); return false; }
    if (act.size()!=0x1038 || std::all_of(act.begin()+8, act.begin()+16, [](char c){return c==0;})) {
        problem=N_("Invalid or incomplete act.dat; RAP was kept.");
        return false;
    }
    if (std::all_of(idps.begin(), idps.end(), [](uint8_t b){return b==0;})) {
        problem=N_("Could not read the console ID; RAP was kept.");
        return false;
    }
    if (!ps3keys::licences()) {
        problem=N_("RAP saved. Making a RIF needs the keys file; see the README.");
        return false;
    }
    uint8_t bytes[0x98]={}, idps_const[16], act_key[16], digest[20];
    put32(bytes,1); put32(bytes+4,0x00010002);
    memcpy(bytes+8,act.data()+8,8);
    memcpy(bytes+0x10,content_id.data(),content_id.size());
    Key key{};
    rap_to_key(rap,key);
    ps3pkg::aes128_encrypt_block(idps.data(),store::license::key(ps3keys::Id::NpdrmConst),idps_const);
    ps3pkg::aes128_decrypt_block(idps_const,(const uint8_t*)act.data()+0x10,act_key);
    ps3pkg::aes128_encrypt_block(act_key,key.data(),bytes+0x50);
    ps3pkg::aes128_encrypt_block(store::license::key(ps3keys::Id::RifKey),bytes+0x40,bytes+0x40);
    put32(bytes+0x60,0x0000012F); put32(bytes+0x64,0x415C0000);
    ps3pkg::sha1(bytes,0x70,digest);
    if (!sign_rif_digest(digest, bytes+0x70)) {
        problem=N_("Could not sign and verify the RIF; RAP was kept.");
        return false;
    }
    rif.assign((const char*)bytes,sizeof bytes);
    return true;
}
Result prepare_at(const Item& item, const std::string& rap_folder, const std::string& home,
                  const std::function<bool(Key&)>& read_idps,
                  const std::vector<std::string>& recovery_folders) {
    Result result;
    if (rap_missing(item.rap) || (lib::trim(item.rap).empty() && valid_content_id(item.content_id))) {
        std::vector<std::string> folders{rap_folder};
        for (const auto& folder : recovery_folders)
            if (std::find(folders.begin(),folders.end(),folder)==folders.end()) folders.push_back(folder);
        const Recovery recovered = recover_at(item,folders,home);
        if (recovered.found) {
            Item found = item;
            found.rap = rap_text(recovered.rap);
            Result prepared = prepare_at(found,rap_folder,home,read_idps);
            if (prepared.ok) {
                prepared.message = lib::Tf("PKG Manager recovered a RAP from {1}.", {lib::T(recovered.source)}) + " " +
                                   lib::T(prepared.message);
                if (!record_recovery(rap_folder,item,recovered))
                    prepared.message += std::string(" ") + lib::T("The recovery label could not be saved.");
            }
            return prepared;
        }
        if (rap_missing(item.rap))
            return {true, lib::T("No matching licence was recovered from local files, archives, profiles or the list's RAP link. "
                                "The PKG can be preserved, but it may not be usable without its licence.") +
                          (recovered.problem.empty() ? "" : " " + lib::T(recovered.problem))};
    }
    if (rap_absent(item.rap)) return result;
    Key rap{};
    if (!decode_rap(item.rap,rap)) return {false,N_("The list's RAP must contain exactly 32 hexadecimal digits.")};
    if (!valid_content_id(item.content_id) || item.content_id.substr(7,9)!=item.title_id)
        return {false,N_("The list has no valid matching content ID for its RAP.")};
    std::string problem;
    if (!lib::make_dirs(rap_folder) ||
        !save(lib::join_path(rap_folder,item.content_id+".rap"),
              std::string((const char*)rap.data(),rap.size()),problem))
        return {false,problem.empty() ? N_("Could not create the RAP folder.") : problem};
    std::vector<lib::DirEntry> users;
    lib::list_dir(home,users,false);
    std::sort(users.begin(),users.end(),[](const auto& a,const auto& b){return a.name<b.name;});
    std::vector<std::string> folders;
    for (const auto& user:users) {
        if (!user.is_dir || user.name.size()!=8 ||
            user.name.find_first_not_of("0123456789")!=std::string::npos) continue;
        const std::string at=lib::join_path(lib::join_path(home,user.name),"exdata");
        if (lib::file_exists(lib::join_path(at,"act.dat"))) folders.push_back(at);
    }
    if (folders.empty()) return {true,N_("RAP saved. No activated account (act.dat) was found; RIF skipped.")};
    if (!ps3keys::licences()) return {true,N_("RAP saved. Making a RIF needs the keys file; see the README.")};
    Key idps{};
    if (!read_idps(idps)) return {false,N_("Could not read the console ID; RAP was kept.")};
    int saved = 0, kept = 0;
    std::string failure;
    for (const auto& folder : folders) {
        std::string act,rif,why;
        if (!lib::read_file(lib::join_path(folder,"act.dat"),act,0x1038)) { failure="Could not read "+folder+"/act.dat; RAP was kept."; continue; }
        if (!make_rif(rap,item.content_id,act,idps,rif,why)) { failure=why; continue; }
        const std::string target=lib::join_path(folder,item.content_id+".rif");
        std::string old;
        if (lib::read_file(raw_rif_path(target),old,0x98) && old.size()==rif.size() &&
            old.compare(0,0x60,rif,0,0x60)==0) { ++kept; continue; }
        if (!save(target,rif,why)) { failure=why; continue; }
        ++saved;
    }
    if (saved+kept==0) return {false,failure};
    std::string message = lib::T(saved ? N_("RAP and RIF saved") : N_("RAP saved; existing RIF kept"));
    if (folders.size()>1)
        message += " (" + lib::Tf("{1} of {2} accounts", {std::to_string(saved+kept), std::to_string(folders.size())}) + ")";
    message += ".";
    if (!failure.empty()) message += " " + lib::T(failure);
    return {true,message};
}
void use_console_paths(bool on) { g_console_paths = on; }
}

