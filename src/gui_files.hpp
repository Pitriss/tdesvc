#pragma once
#include "config.hpp"

// Read only regular files, never follow a definition/log symlink. Bound GUI
// allocations; a log snapshot is the last 64 KiB of the current file.
inline std::string read_gui_file(const fs::path &path, size_t limit, bool tail=false) {
    int fd=open(path.c_str(),O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
    if(fd<0) throw std::runtime_error(err("open "+path.string()));
    try {
        struct stat st{};
        if(fstat(fd,&st)<0 || !S_ISREG(st.st_mode))
            throw std::runtime_error("not a regular file: "+path.string());
        if(st.st_size<0) throw std::runtime_error("invalid file size");
        bool truncated=static_cast<uintmax_t>(st.st_size)>limit;
        if(truncated && !tail) throw std::runtime_error("definition exceeds editor size limit");
        if(truncated && lseek(fd,st.st_size-static_cast<off_t>(limit),SEEK_SET)<0)
            throw std::runtime_error(err("seek "+path.string()));
        std::string result;
        char buf[4096];
        while(result.size()<limit) {
            ssize_t n=read(fd,buf,std::min(sizeof(buf),limit-result.size()));
            if(n<0 && errno==EINTR) continue;
            if(n<0) throw std::runtime_error(err("read "+path.string()));
            if(!n) break;
            result.append(buf,static_cast<size_t>(n));
        }
        if(!tail && result.size()==limit) {
            char extra; ssize_t n;
            do { n=read(fd,&extra,1); } while(n<0 && errno==EINTR);
            if(n!=0) throw std::runtime_error("definition exceeds editor size limit or read failed");
        }
        close(fd);fd=-1;
        if(truncated) {
            auto pos=result.find('\n');
            if(pos!=std::string::npos) result.erase(0,pos+1);
            result.insert(0,"[Showing recent log output]\n");
        }
        return result;
    } catch(...) {if(fd>=0)close(fd);throw;}
}
constexpr size_t GUI_DEFINITION_LIMIT=256*1024;
// Validate with exactly the same parser as the supervisor before publication.
// Refuse changes made by another editor since the file was opened.
inline void save_gui_definition(const fs::path &path,const std::string &original,
                                const std::string &body) {
    if(body.size()>GUI_DEFINITION_LIMIT || body.find('\0')!=std::string::npos)
        throw std::runtime_error("invalid or oversized definition");
    if(read_gui_file(path,GUI_DEFINITION_LIMIT)!=original)
        throw std::runtime_error("definition changed on disk; reopen it before editing");
    std::string pattern=(path.parent_path()/".edit-XXXXXX").string();
    std::vector<char> temp(pattern.begin(),pattern.end());temp.push_back(0);
    int fd=mkstemp(temp.data());
    if(fd<0) throw std::runtime_error(err("create temporary definition"));
    try {
        size_t pos=0;
        while(pos<body.size()) {
            ssize_t n=write(fd,body.data()+pos,body.size()-pos);
            if(n<0 && errno==EINTR) continue;
            if(n<=0) throw std::runtime_error(err("write temporary definition"));
            pos+=static_cast<size_t>(n);
        }
        if(fsync(fd)<0) throw std::runtime_error(err("sync temporary definition"));
        int result=close(fd);fd=-1;
        if(result<0) throw std::runtime_error(err("close temporary definition"));
        (void)load_spec(temp.data());
        if(read_gui_file(path,GUI_DEFINITION_LIMIT)!=original)
            throw std::runtime_error("definition changed on disk; reopen it before editing");
        if(rename(temp.data(),path.c_str())<0)
            throw std::runtime_error(err("replace definition"));
    } catch(...) {if(fd>=0)close(fd);unlink(temp.data());throw;}
}

// New definitions and exports are published atomically without overwriting
// existing files (including symlinks), even if another editor races us.
inline void write_new_gui_definition(const fs::path &path,const std::string &body) {
    if(body.size()>GUI_DEFINITION_LIMIT||body.find('\0')!=std::string::npos)
        throw std::runtime_error("invalid or oversized definition");
    std::istringstream input(body);(void)parse_spec(input,path);
    auto pattern=(path.parent_path()/".new-XXXXXX").string();
    std::vector<char> temp(pattern.begin(),pattern.end());temp.push_back(0);
    int fd=mkstemp(temp.data());
    if(fd<0)throw std::runtime_error(err("create temporary definition"));
    try {
        size_t pos=0;
        while(pos<body.size()) {
            ssize_t n=write(fd,body.data()+pos,body.size()-pos);
            if(n<0&&errno==EINTR)continue;
            if(n<=0)throw std::runtime_error(err("write definition"));
            pos+=static_cast<size_t>(n);
        }
        if(fsync(fd)<0)throw std::runtime_error(err("sync definition"));
        int result=close(fd);fd=-1;
        if(result<0)throw std::runtime_error(err("close definition"));
        if(link(temp.data(),path.c_str())<0) {
            if(errno==EEXIST)throw std::runtime_error("file already exists: "+path.string());
            throw std::runtime_error(err("publish "+path.string()));
        }
    }catch(...){if(fd>=0)close(fd);unlink(temp.data());throw;}
    unlink(temp.data());
}
