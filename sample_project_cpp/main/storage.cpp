#include "storage.h"
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cstddef>
#include <ctime>
#include <atomic>
#include <algorithm>
#include <cerrno>
#include <cstring>
#include <dirent.h>
#include <string>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>
#include <vector>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_littlefs.h"
#include "esp_timer.h"

static constexpr char BASE[] = "/archive";
static constexpr char PENDING[] = "/archive/pending.bin";
static constexpr char TAG[] = "DIAGNOSTICS";
static constexpr size_t PAGE_SIZE = 50;
static bool storageOK = false;
static std::atomic<uint32_t> lost{0};
static std::atomic<bool> storageNoSpace{false};
static std::atomic<int64_t> lastStm32ActivityUs{0};
static SemaphoreHandle_t storageMutex;

// Identyczny format binarny jak w wersji Arduino.
struct Record {
    char timestamp[32];
    char message[129];
    uint8_t fixed;
    uint8_t reserved[14];
};
static_assert(sizeof(Record) == 176);
static_assert(offsetof(Record, fixed) == 161);

class Lock {
public:
    Lock() { xSemaphoreTake(storageMutex, portMAX_DELAY); }
    ~Lock() { xSemaphoreGive(storageMutex); }
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;
};
static bool clockOK() { return time(nullptr) >= 1700000000; }
static std::string stamp(bool dayOnly = false) {
    timeval tv{}; tm local{};
    if (gettimeofday(&tv, nullptr) != 0 || tv.tv_sec < 1700000000 || !localtime_r(&tv.tv_sec, &local))
        return dayOnly ? "unsynced" : "Brak czasu NTP";
    char b[64];
    if (dayOnly) { strftime(b, sizeof(b), "%Y-%m-%d", &local); return b; }
    char base[24]; strftime(base, sizeof(base), "%Y-%m-%d %H:%M:%S", &local);
    snprintf(b, sizeof(b), "%s.%03ld", base, long(tv.tv_usec / 1000));
    return b;
}
static bool validDay(const std::string& d) {
    if (d == "unsynced") return true;
    if (d.size() != 10) return false;
    for (size_t i=0;i<10;++i) {
        if (i==4 || i==7) { if(d[i]!='-') return false; }
        else if(d[i]<'0'||d[i]>'9') return false;
    }
    return true;
}
static std::string pathFor(const std::string& d) { return std::string(BASE)+"/err_"+d+".bin"; }
static std::string quoted(const std::string& s) {
    std::string out="\"";
    for(unsigned char c:s) {
        if(c=='"'||c=='\\') {out+='\\';out+=char(c);}
        else if(c<32||c>=127) out+='?'; else out+=char(c);
    }
    return out+'"';
}
static const char* boolean(bool v) {return v?"true":"false";}
static bool appendRecordToPathLocked(const std::string& path, const Record& record) {
    FILE* file = fopen(path.c_str(), "ab");
    if(!file){ESP_LOGE(TAG,"Open failed: %s",path.c_str());return false;}
    bool ok = fseek(file, 0, SEEK_END) == 0;
    long originalLength = ok ? ftell(file) : -1;
    if (originalLength < 0) ok = false;
    if (ok && fwrite(&record,1,sizeof(record),file)!=sizeof(record)) ok=false;
    if (fflush(file)!=0)ok=false;
    if (ok && fsync(fileno(file))!=0)ok=false;
    if (!ok && originalLength >= 0) {
        clearerr(file);
        if (ftruncate(fileno(file), off_t(originalLength)) != 0 ||
            fsync(fileno(file)) != 0) {
            ESP_LOGE(TAG, "Failed to roll back partial record in %s", path.c_str());
        }
    }
    if (fclose(file)!=0)ok=false;
    return ok;
}

static bool appendRecordLocked(const std::string& day, const Record& record) {
    return appendRecordToPathLocked(pathFor(day), record);
}

static int compactFixedRecordsLocked(const std::string& day, size_t maxRemove) {
    std::string path = pathFor(day);
    FILE* file = fopen(path.c_str(), "r+b");
    if (!file) return errno == ENOENT ? 0 : -1;

    long length = -1;
    if (fseek(file, 0, SEEK_END) == 0) length = ftell(file);
    if (length < 0 || length % long(sizeof(Record)) != 0) {
        fclose(file);
        ESP_LOGE(TAG, "Cannot compact damaged archive: %s", path.c_str());
        return -1;
    }

    size_t count = size_t(length) / sizeof(Record);
    size_t readIndex = 0;
    size_t writeIndex = 0;
    size_t removed = 0;
    bool ok = true;
    while (readIndex < count) {
        Record record{};
        long readOffset = long(readIndex * sizeof(Record));
        if (fseek(file, readOffset, SEEK_SET) != 0 ||
            fread(&record, 1, sizeof(record), file) != sizeof(record)) {
            ok = false;
            break;
        }

        if (record.fixed && removed < maxRemove) {
            ++removed;
        } else {
            if (writeIndex != readIndex) {
                long writeOffset = long(writeIndex * sizeof(Record));
                if (fseek(file, writeOffset, SEEK_SET) != 0 ||
                    fwrite(&record, 1, sizeof(record), file) != sizeof(record)) {
                    ok = false;
                    break;
                }
            }
            ++writeIndex;
        }
        ++readIndex;
    }

    if (removed == 0 || !ok) {
        if (!ok) ESP_LOGE(TAG, "Archive compaction failed: %s", path.c_str());
        fclose(file);
        return ok ? 0 : -1;
    }

    off_t newLength = off_t(writeIndex * sizeof(Record));
    if (fflush(file) != 0 ||
        ftruncate(fileno(file), newLength) != 0 ||
        fsync(fileno(file)) != 0) {
        ok = false;
    }
    if (fclose(file) != 0) ok = false;
    if (!ok) {
        ESP_LOGE(TAG, "Could not finish archive compaction: %s", path.c_str());
        return -1;
    }
    if (writeIndex == 0 && unlink(path.c_str()) != 0 && errno != ENOENT) {
        ESP_LOGE(TAG, "Could not remove empty archive: %s", path.c_str());
        return -1;
    }
    ESP_LOGW(TAG, "Removed %u repaired record(s) from %s",
             static_cast<unsigned>(removed), path.c_str());
    return int(removed);
}

static bool manageSpaceLocked() {
    size_t capacity = 0, used = 0;
    if (!storageOK) return false;
    if (esp_littlefs_info("storage", &capacity, &used) != ESP_OK || capacity == 0) {
        ESP_LOGE(TAG, "Could not read LittleFS usage for space management");
        storageNoSpace.store(false, std::memory_order_relaxed);
        return false;
    }
    if (used * 100 <= capacity * 95) {
        storageNoSpace.store(false, std::memory_order_relaxed);
        return true;
    }

    DIR* dir = opendir(BASE);
    if (!dir) {
        ESP_LOGE(TAG, "Cannot list archive for space management");
        storageNoSpace.store(true, std::memory_order_relaxed);
        return false;
    }

    std::vector<std::string> days;
    while (auto* entry = readdir(dir)) {
        std::string name = entry->d_name;
        if (name.size() < 9 || name.rfind("err_", 0) != 0 ||
            name.substr(name.size() - 4) != ".bin") continue;
        std::string day = name.substr(4, name.size() - 8);
        if (validDay(day)) days.push_back(day);
    }
    closedir(dir);
    std::sort(days.begin(), days.end(), [](const std::string& a, const std::string& b) {
        if (a == "unsynced") return false;
        if (b == "unsynced") return true;
        return a < b;
    });

    for (const auto& day : days) {
        for (;;) {
            if (esp_littlefs_info("storage", &capacity, &used) != ESP_OK || capacity == 0) {
                ESP_LOGE(TAG, "Could not refresh LittleFS usage during cleanup");
                storageNoSpace.store(false, std::memory_order_relaxed);
                return false;
            }
            if (used * 10 < capacity * 9) {
                storageNoSpace.store(false, std::memory_order_relaxed);
                return true;
            }

            size_t needed = used - (capacity * 9 / 10);
            size_t removeCount = (needed + sizeof(Record) - 1) / sizeof(Record);
            if (removeCount == 0) removeCount = 1;
            int removed = compactFixedRecordsLocked(day, removeCount);
            if (removed < 0) {
                storageNoSpace.store(true, std::memory_order_relaxed);
                return false;
            }
            if (removed == 0) break;
            if (esp_littlefs_info("storage", &capacity, &used) != ESP_OK) {
                ESP_LOGE(TAG, "Could not refresh LittleFS usage after cleanup");
                storageNoSpace.store(false, std::memory_order_relaxed);
                return false;
            }
            if (used * 10 < capacity * 9) {
                storageNoSpace.store(false, std::memory_order_relaxed);
                return true;
            }
            vTaskDelay(1);
        }
    }

    storageNoSpace.store(true, std::memory_order_relaxed);
    ESP_LOGW(TAG, "Storage above 95%% and no repaired records remain to remove");
    return false;
}

void storage_sync_pending() {
    if(!storageOK || !clockOK())return;

    Lock lock;
    std::string day=stamp(true);
    std::string timestamp=stamp();

    FILE* unsynced=fopen(pathFor("unsynced").c_str(),"rb");
    if(unsynced){
        bool ok=true;
        for(;;){
            Record record{};
            size_t read=fread(&record,1,sizeof(record),unsynced);
            if(read==0)break;
            if(read!=sizeof(record)){ok=false;break;}
            snprintf(record.timestamp,sizeof(record.timestamp),"%s",timestamp.c_str());
            if(!appendRecordLocked(day,record))ok=false;
        }
        fclose(unsynced);
        if(ok&&unlink(pathFor("unsynced").c_str())!=0&&errno!=ENOENT)++lost;
        else if(!ok)++lost;
    }

    FILE* pending=fopen(PENDING,"rb");
    if(pending){
        bool ok=true;
        for(;;){
            Record record{};
            size_t read=fread(&record,1,sizeof(record),pending);
            if(read==0)break;
            if(read!=sizeof(record)){ok=false;break;}
            snprintf(record.timestamp,sizeof(record.timestamp),"%s",timestamp.c_str());
            if(!appendRecordLocked(day,record))ok=false;
        }
        fclose(pending);
        if(ok&&unlink(PENDING)!=0&&errno!=ENOENT)++lost;
        else if(!ok)++lost;
    }
}

void storage_save(const std::string& msg) {
    if(msg=="PING"||msg=="PONG"||msg=="STM32:PING"||msg=="STM32:PONG"||
       msg.rfind("PONG",0)==0||msg.rfind("STM32:PONG",0)==0)return;
    if(!storageOK){++lost;return;}

    storage_sync_pending();

    Record r{};
    snprintf(r.message,sizeof(r.message),"%s",msg.c_str());

    if(!clockOK()){
        Lock lock;
        manageSpaceLocked();
        bool ok=appendRecordToPathLocked(PENDING,r);
        if(!ok)++lost;
        else {
            ESP_LOGW(TAG,"Ramka oczekuje na synchronizację czasu NTP: %s",msg.c_str());
            manageSpaceLocked();
        }
        return;
    }

    auto ts=stamp();
    auto day=ts.substr(0,10);
    snprintf(r.timestamp,sizeof(r.timestamp),"%s",ts.c_str());
    ESP_LOGI(TAG,"[%s] %s",ts.c_str(),msg.c_str());

    Lock lock;
    manageSpaceLocked();
    if(!appendRecordLocked(day,r)){
        ++lost;
        ESP_LOGE(TAG,"Archive write failed");
        size_t capacity = 0, used = 0;
        if (esp_littlefs_info("storage", &capacity, &used) == ESP_OK &&
            capacity > 0 && used * 100 > capacity * 95) {
            storageNoSpace.store(true, std::memory_order_relaxed);
        }
    } else {
        ESP_LOGI(TAG,"ARCHIVE SAVED: %s",day.c_str());
        manageSpaceLocked();
    }
}
static esp_err_t json(httpd_req_t* req,const std::string& s,const char* status="200 OK") {
    httpd_resp_set_status(req,status);httpd_resp_set_type(req,"application/json");httpd_resp_set_hdr(req,"Cache-Control","no-store");
    return httpd_resp_send(req,s.c_str(),s.size());
}
static std::string arg(httpd_req_t* req,const char* key){
    char query[256],value[64];
    if(httpd_req_get_url_query_str(req,query,sizeof(query))!=ESP_OK)return {};
    if(httpd_query_key_value(query,key,value,sizeof(value))!=ESP_OK)return {};
    return value;
}
static bool number(const std::string& s,size_t& v){
    if (s.empty() || s.size() > 7) {
    return false;
}

v = 0;
    for(char c:s){if(c<'0'||c>'9')return false;v=v*10+(c-'0');}return true;
}
esp_err_t handleClear(httpd_req_t* req) {
    if(!storageOK)return json(req,"{\"error\":\"LittleFS niedostepny\"}","503 Service Unavailable");

    Lock lock;
    DIR* dir=opendir(BASE);
    size_t removed=0;
    bool ok=true;
    if(dir){
        while(auto* entry=readdir(dir)){
            std::string name=entry->d_name;
            if(name=="."||name=="..")continue;
            if(name=="pending.bin"||
               (name.size()>8&&name.rfind("err_",0)==0&&name.size()>=13&&name.substr(name.size()-4)==".bin")){
                std::string path=std::string(BASE)+"/"+name;
                if(unlink(path.c_str())==0)++removed;
                else ok=false;
            }
        }
        closedir(dir);
    }else ok=false;

    lost.store(0,std::memory_order_relaxed);
    storageNoSpace.store(false, std::memory_order_relaxed);
    if(!ok)return json(req,"{\"error\":\"Nie udalo sie usunac czesci logow\"}","500 Internal Server Error");
    return json(req,"{\"ok\":true,\"removed\":"+std::to_string(removed)+"}");
}

esp_err_t handleDays(httpd_req_t* req){
    storage_sync_pending();
    std::string out; size_t capacity=0,used=0;
    {
        Lock lock;
        if(storageOK) {
            manageSpaceLocked();
            if (esp_littlefs_info("storage",&capacity,&used) != ESP_OK) {
                ESP_LOGE(TAG, "Could not read LittleFS usage");
            }
        }
        int64_t lastActivity = lastStm32ActivityUs.load(std::memory_order_relaxed);
        bool stm32Online = lastActivity > 0 && esp_timer_get_time() - lastActivity < 7000 * 1000;
        out="{\"today\":"+quoted(stamp(true))+",\"time\":"+quoted(stamp())+",\"ntp\":"+boolean(clockOK())+",\"storage\":"+boolean(storageOK)+",\"stm32\":"+boolean(stm32Online)+",\"noSpace\":"+boolean(storageNoSpace.load(std::memory_order_relaxed))+",\"lost\":"+std::to_string(lost.load())+",\"used\":"+std::to_string(used)+",\"capacity\":"+std::to_string(capacity)+",\"days\":[";
        DIR* dir=storageOK?opendir(BASE):nullptr; bool first=true;
        if(dir){while(auto* e=readdir(dir)){
            std::string name=e->d_name;
            if(name.size()<9||name.rfind("err_",0)!=0||name.substr(name.size()-4)!=".bin")continue;
            auto day=name.substr(4,name.size()-8);if(!validDay(day))continue;
            struct stat st{};if(stat(pathFor(day).c_str(),&st)!=0||!S_ISREG(st.st_mode))continue;
            if (!first) {
    out += ',';
}

first = false;

out += "{\"day\":" + quoted(day)
    + ",\"count\":"
    + std::to_string(st.st_size / sizeof(Record))
    + "}";
        }closedir(dir);}
        out+="]}";
    }
    return json(req,out);
}
esp_err_t handleRecords(httpd_req_t* req){
    auto day=arg(req,"day"),filter=arg(req,"filter"),p=arg(req,"page");size_t page=0;
    if(!validDay(day)||(!p.empty()&&!number(p,page))||page>100000)return json(req,"{\"error\":\"Nieprawidlowe dane\"}","400 Bad Request");
    if(!storageOK)return json(req,"{\"error\":\"LittleFS niedostepny\"}","503 Service Unavailable");
    size_t total=0,fixed=0,matched=0,emitted=0;bool damaged=false;std::string rows="[";
    {
        Lock lock; FILE* f=fopen(pathFor(day).c_str(),"rb");
        if(f){long n=-1;if(fseek(f,0,SEEK_END)==0)n=ftell(f);
            if(n<0)damaged=true;else{total=n/sizeof(Record);damaged=n%sizeof(Record)!=0;}
            for(size_t i=total;i>0;--i){Record r{};
                if(fseek(f,long((i-1)*sizeof(Record)),SEEK_SET)!=0||fread(&r,1,sizeof(r),f)!=sizeof(r)){damaged=true;break;}
                r.timestamp[31]=0;r.message[128]=0;if(r.fixed)++fixed;
                bool include=filter=="active"?!r.fixed:filter=="fixed"?!!r.fixed:true;
                if(include&&matched++>=page*PAGE_SIZE&&emitted<PAGE_SIZE){
                    if(emitted++)rows+=',';
                    rows+="{\"id\":"+std::to_string(i-1)+",\"time\":"+quoted(r.timestamp)+",\"message\":"+quoted(r.message)+",\"fixed\":"+boolean(r.fixed)+"}";
                }
                if(i%32==0)vTaskDelay(1);
            }fclose(f);
        }else if(errno!=ENOENT)damaged=true;
    }
    rows+=']';return json(req,"{\"total\":"+std::to_string(total)+",\"fixed\":"+std::to_string(fixed)+",\"matched\":"+std::to_string(matched)+",\"damaged\":"+boolean(damaged)+",\"rows\":"+rows+"}");
}
esp_err_t handleFix(httpd_req_t* req){
    auto day=arg(req,"day"),idText=arg(req,"id"),value=arg(req,"fixed");size_t id=0;
    if(!validDay(day)||!number(idText,id)||(value!="0"&&value!="1"))return json(req,"{\"error\":\"Nieprawidlowe dane\"}","400 Bad Request");
    if(!storageOK)return json(req,"{\"error\":\"LittleFS niedostepny\"}","503 Service Unavailable");
    bool ok=false,missing=false;
    {
        Lock lock;FILE* f=fopen(pathFor(day).c_str(),"r+b");
        if(!f)missing=true;else{
            long n=-1;if(fseek(f,0,SEEK_END)==0)n=ftell(f);
            if(n<0||id>=size_t(n)/sizeof(Record))missing=true;
            else{uint8_t flag=value=="1"?1:0,check=255;long pos=long(id*sizeof(Record)+offsetof(Record,fixed));
                ok=fseek(f,pos,SEEK_SET)==0&&fwrite(&flag,1,1,f)==1&&fflush(f)==0&&fsync(fileno(f))==0&&fseek(f,pos,SEEK_SET)==0&&fread(&check,1,1,f)==1&&check==flag;
            }if(fclose(f)!=0)ok=false;
        }
    }
    if(missing)return json(req,"{\"error\":\"Brak rekordu\"}","404 Not Found");
    return json(req,ok?"{\"ok\":true}":"{\"error\":\"Blad zapisu\"}",ok?"200 OK":"500 Internal Server Error");
}

static std::string csvField(const std::string& value) {
    std::string out = "\"";
    for (char c : value) {
        if (c == '"') out += "\"\"";
        else out += c;
    }
    out += '"';
    return out;
}

static std::string boundedString(const char* value, size_t maxLength) {
    size_t length = 0;
    while (length < maxLength && value[length] != '\0') ++length;
    return std::string(value, length);
}

static esp_err_t sendCsvFile(httpd_req_t* req, const std::string& path, const std::string& day) {
    FILE* file = fopen(path.c_str(), "rb");
    if (!file) {
        if (errno == ENOENT) return ESP_OK;
        ESP_LOGE(TAG, "CSV export could not open %s", path.c_str());
        return ESP_FAIL;
    }

    esp_err_t result = ESP_OK;
    for (;;) {
        Record record{};
        size_t count = fread(&record, 1, sizeof(record), file);
        if (count == 0) {
            if (ferror(file)) result = ESP_FAIL;
            break;
        }
        if (count != sizeof(record)) {
            ESP_LOGW(TAG, "CSV export skipped truncated record in %s", path.c_str());
            break;
        }

        std::string line = csvField(day) + "," +
            csvField(boundedString(record.timestamp, sizeof(record.timestamp))) + "," +
            csvField(boundedString(record.message, sizeof(record.message))) + "," +
            csvField(record.fixed ? "true" : "false") + "\r\n";
        result = httpd_resp_send_chunk(req, line.c_str(), line.size());
        if (result != ESP_OK) break;
    }
    if (fclose(file) != 0 && result == ESP_OK) result = ESP_FAIL;
    return result;
}

esp_err_t handleExport(httpd_req_t* req) {
    if (!storageOK) return json(req, "{\"error\":\"LittleFS niedostepny\"}", "503 Service Unavailable");

    Lock lock;
    httpd_resp_set_type(req, "text/csv; charset=utf-8");
    if (httpd_resp_set_hdr(req, "Content-Disposition", "attachment; filename=\"logger-archive.csv\"") != ESP_OK ||
        httpd_resp_set_hdr(req, "Cache-Control", "no-store") != ESP_OK) {
        ESP_LOGE(TAG, "Could not set CSV response headers");
        return ESP_FAIL;
    }

    static constexpr char HEADER[] = "\"day\",\"timestamp\",\"message\",\"fixed\"\r\n";
    esp_err_t result = httpd_resp_send_chunk(req, HEADER, sizeof(HEADER) - 1);
    if (result != ESP_OK) return result;

    DIR* dir = opendir(BASE);
    if (!dir) {
        ESP_LOGE(TAG, "CSV export could not list archive");
        return ESP_FAIL;
    }
    std::vector<std::string> days;
    bool hasPending = false;
    while (auto* entry = readdir(dir)) {
        std::string name = entry->d_name;
        if (name == "pending.bin") {
            hasPending = true;
            continue;
        }
        if (name.size() < 9 || name.rfind("err_", 0) != 0 ||
            name.substr(name.size() - 4) != ".bin") continue;
        std::string day = name.substr(4, name.size() - 8);
        if (validDay(day)) days.push_back(day);
    }
    closedir(dir);
    std::sort(days.begin(), days.end(), [](const std::string& a, const std::string& b) {
        if (a == "unsynced") return false;
        if (b == "unsynced") return true;
        return a < b;
    });

    for (const auto& day : days) {
        result = sendCsvFile(req, pathFor(day), day);
        if (result != ESP_OK) {
            ESP_LOGE(TAG, "CSV export failed while reading day %s", day.c_str());
            return result;
        }
    }
    if (hasPending) {
        result = sendCsvFile(req, PENDING, "pending");
        if (result != ESP_OK) {
            ESP_LOGE(TAG, "CSV export failed while reading pending records");
            return result;
        }
    }
    return httpd_resp_send_chunk(req, nullptr, 0);
}

void storage_note_lost() { ++lost; }

void storage_note_stm32_online() {
    lastStm32ActivityUs.store(esp_timer_get_time(), std::memory_order_relaxed);
}

bool storage_init() {
    storageMutex = xSemaphoreCreateMutex();
    if (!storageMutex) { ESP_LOGE(TAG, "Mutex allocation failed"); return false; }
    setenv("TZ", "CET-1CEST,M3.5.0/2,M10.5.0/3", 1);
    tzset();
    esp_vfs_littlefs_conf_t fs{};
    fs.base_path = BASE;
    fs.partition_label = "storage";
    fs.format_if_mount_failed = false;
    esp_err_t mount = esp_vfs_littlefs_register(&fs);
    storageOK = mount == ESP_OK;
    if (storageOK) ESP_LOGI(TAG, "LittleFS READY");
    else ESP_LOGE(TAG, "LittleFS unavailable: %s", esp_err_to_name(mount));
    // Keep diagnostics online even when storage cannot be mounted.
    return true;
}
