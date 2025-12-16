#include<iostream>
#include <unistd.h>
#include <sys/socket.h> 
#include <netinet/in.h>
#include <fcntl.h>
#include <arpa/inet.h>
#include <vector>
#include <cstring>
#include <sstream> 
#include <sys/stat.h> 
#include <openssl/sha.h>
#include <iomanip>
#include <openssl/evp.h>
#include <queue>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <functional>
#include <future>
#include <atomic>
#include <sys/time.h>
using namespace std;

const int PIECE_SIZE = (512 * 1024);
string globalClientIp;
string globalClientPort;
string globalIp1,globalIp2;
int globalPort1,globalPort2;

mutex trackerMutex;

class ThreadPool {
public:
    ThreadPool(size_t numThreads = 8) : stop(false) {
        for (size_t i = 0; i < numThreads; i++) {
            workers.emplace_back([this] {
                while (true) {
                    std::function<void()> task;

                    {   // critical section
                        std::unique_lock<std::mutex> lock(this->queueMutex);
                        this->condition.wait(lock, [this] {
                            return this->stop || !this->tasks.empty();
                        });
                        if (this->stop && this->tasks.empty())
                            return; // exit thread
                        task = std::move(this->tasks.front());
                        this->tasks.pop();
                    }
                    task(); // execute the task
                }
            });
        }
    }

    // submit a task to the pool
    template<class F, class... Args>
    auto enqueue(F&& f, Args&&... args)
        -> std::future<typename std::invoke_result<F, Args...>::type> {

        using return_type = typename std::invoke_result<F, Args...>::type;

        auto taskPtr = std::make_shared<std::packaged_task<return_type()>>(
            std::bind(std::forward<F>(f), std::forward<Args>(args)...)
        );

        std::future<return_type> res = taskPtr->get_future();
        {
            std::unique_lock<std::mutex> lock(queueMutex);
            if (stop)
                throw std::runtime_error("enqueue on stopped ThreadPool");
            tasks.emplace([taskPtr]() { (*taskPtr)(); });
        }
        condition.notify_one();
        return res;
    }

    ~ThreadPool() {
        {   // signal stop
            std::unique_lock<std::mutex> lock(queueMutex);
            stop = true;
        }
        condition.notify_all(); // wake up all workers
        for (std::thread &worker : workers)
            worker.join();
    }

private:
    std::vector<std::thread> workers;
    std::queue<std::function<void()>> tasks;

    std::mutex queueMutex;
    std::condition_variable condition;
    std::atomic<bool> stop;
};

int connectTracker(string ip,int port){
    int fd = socket(AF_INET,SOCK_STREAM,0);
    if(fd == 0)return -1;
    struct sockaddr_in address;
    address.sin_family = AF_INET; 
    address.sin_port = htons(port);
    if(inet_pton(AF_INET, ip.c_str(), &address.sin_addr) <= 0){
        return -1;
    }
    if(connect(fd, (struct sockaddr*)&address, sizeof(address)) < 0){
        return -1;
    }
    string handshake = "I_AM_CLIENT";
    send(fd, handshake.c_str(), handshake.size(), 0);
    return fd;
}
string hashToHex(const unsigned char* hash, size_t length) {
    ostringstream oss;
    for (size_t i = 0; i < length; i++) {
        oss << hex << setw(2) << setfill('0') << (int)hash[i];
    }
    return oss.str(); 
}

string sha1OfBufferEVP(const char* data, size_t len) {
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    EVP_DigestInit_ex(ctx, EVP_sha1(), nullptr);
    EVP_DigestUpdate(ctx, data, len);

    unsigned char hash[EVP_MAX_MD_SIZE];
    unsigned int hashLen = 0;
    EVP_DigestFinal_ex(ctx, hash, &hashLen);
    EVP_MD_CTX_free(ctx);

    return hashToHex(hash, SHA_DIGEST_LENGTH);
}

bool createFileHash(string filePath,string& blockHash,string& fullHash,int& fileSize){
    int fd = open(filePath.c_str(),O_RDONLY);
    if(fd < 0){
        cerr << "Unable to open given file\n";
        return false;
    }
    struct stat st;
    if (fstat(fd, &st) == 0) {
        // cout << "File size : "<< st.st_size << endl;
        fileSize = st.st_size;
    }
    EVP_MD_CTX* shaFull = EVP_MD_CTX_new();
    EVP_DigestInit_ex(shaFull, EVP_sha1(), nullptr);
    unsigned char buffer[PIECE_SIZE];
    ssize_t bytesRead;
    size_t pieceIndex = 0;

    while ((bytesRead = read(fd, buffer, PIECE_SIZE)) > 0){
        EVP_DigestUpdate(shaFull, buffer, bytesRead);

        EVP_MD_CTX* shaPiece = EVP_MD_CTX_new();
        EVP_DigestInit_ex(shaPiece, EVP_sha1(), nullptr);
        EVP_DigestUpdate(shaPiece, buffer, bytesRead);

        unsigned char pieceHash[EVP_MAX_MD_SIZE];
        unsigned int pieceLen = 0;
        EVP_DigestFinal_ex(shaPiece,pieceHash,&pieceLen);

        EVP_MD_CTX_free(shaPiece);

        string pce = hashToHex(pieceHash,SHA_DIGEST_LENGTH);

        // cout << "Piece hash : " << pce << endl;
        blockHash += (pce + " ");
    }

    unsigned char fileHash[EVP_MAX_MD_SIZE];
    unsigned int fileLen = 0;
    EVP_DigestFinal_ex(shaFull, fileHash, &fileLen);
    EVP_MD_CTX_free(shaFull);

    fullHash = hashToHex(fileHash,SHA_DIGEST_LENGTH);

        // cout << "Full hash : " << fullHash << endl;

    blockHash.pop_back();    
    return true;
}
void startSeederServer(string clientIp, int port) {
    int serverFd = socket(AF_INET, SOCK_STREAM, 0);
    int opt = 1;
    setsockopt(serverFd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    sockaddr_in addr;
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(port);

    if (bind(serverFd, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        cerr << "Bind failed\n";
        return;
    }
    listen(serverFd, 10);

    while (true) {
        int newSock = accept(serverFd, nullptr, nullptr);
        thread([newSock]() {
            char buffer[1024] = {0};
            read(newSock, buffer, sizeof(buffer));
            string req(buffer);

            string cmd, filename;
            int chunkIndex;
            stringstream ss(req);
            ss >> cmd >> filename >> chunkIndex;

            if (cmd == "get_chunk") {
                // cout << "I got get chunk command : " << cmd << " , " << filename << " , " << chunkIndex << endl;
                int fd = open(filename.c_str(), O_RDONLY);
                if (fd < 0) { close(newSock); return; }
                lseek(fd, chunkIndex * PIECE_SIZE, SEEK_SET);

                char chunkBuf[PIECE_SIZE];
                int br = read(fd, chunkBuf, PIECE_SIZE);
                // cout << "I read chunk number: " << chunkIndex << " and the bytes i read are : " << br << endl;
                send(newSock, chunkBuf, br, 0);
                close(fd);
            }
            close(newSock);
        }).detach();
    }
}
bool verifyBlockWithTracker(string& gid,string& filename, int chunkIndex,string& hash) {
    string cmd = "get_block_status " + gid + " " + filename + " " +to_string(chunkIndex) + " " + hash + "\n";
    // lock_guard<mutex> lk(trackerMutex);
    int fd = connectTracker(globalIp1,globalPort1);
    if(fd < 0){
        fd = connectTracker(globalIp2,globalPort2);
    }
    send(fd, cmd.c_str(), cmd.size(), 0);

    char buffer[1024] = {0};
    int br = read(fd, buffer, sizeof(buffer));
    if (br <= 0) return false;

    close(fd);

    string reply(buffer);
    return reply.rfind("Verified", 0) == 0;  
}
string computeFullFileHash(string filePath) {
    EVP_MD_CTX* shaFull = EVP_MD_CTX_new();
    EVP_DigestInit_ex(shaFull, EVP_sha1(), nullptr);

    int fd = open(filePath.c_str(), O_RDONLY);
    if (fd < 0) return "";

    char buffer[PIECE_SIZE];
    ssize_t br;
    while ((br = read(fd, buffer, PIECE_SIZE)) > 0) {
        EVP_DigestUpdate(shaFull, buffer, br);
    }
    close(fd);

    unsigned char fileHash[EVP_MAX_MD_SIZE];
    unsigned int fileLen = 0;
    EVP_DigestFinal_ex(shaFull, fileHash, &fileLen);
    EVP_MD_CTX_free(shaFull);

    return hashToHex(fileHash, SHA_DIGEST_LENGTH);
}
bool verifyFullFileWithTracker(int trackerFd, string gid,string filename, string hash) {
    string cmd = "get_file_status " + gid + " " + filename + " " + hash;
    send(trackerFd, cmd.c_str(), cmd.size(), 0);

    char buffer[1024] = {0};
    int br = read(trackerFd, buffer, sizeof(buffer));
    if (br <= 0) return false;

    string reply(buffer);
    return reply.rfind("Verified", 0) == 0;
}


bool requestChunk(string seeder, string gid, string filePath,int chunkIndex, int destFd,string fileName, long long fileSize) {
    size_t colon = seeder.find(':');
    string ip = seeder.substr(0, colon);
    int port = stoi(seeder.substr(colon + 1));

    int sfd = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in addr;
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    inet_pton(AF_INET, ip.c_str(), &addr.sin_addr);

    if (connect(sfd, (sockaddr*)&addr, sizeof(addr)) < 0) {
        cerr << "Seeder connect failed: " << seeder << endl;
        return false;
    }

    string msg = "get_chunk " + filePath + " " + to_string(chunkIndex);
    // cout << "Sending message to CLient : " << msg << endl;
    send(sfd, msg.c_str(), msg.size(), 0);

    char buffer[PIECE_SIZE];
    long long totalRead = 0;
    while (totalRead < PIECE_SIZE) {
        ssize_t br = read(sfd, buffer + totalRead, PIECE_SIZE - totalRead);
        if (br <= 0) break;
        totalRead += br;
    }
    close(sfd);

    if (totalRead <= 0) {
        cerr << "Failed to read chunk " << chunkIndex << " from " << seeder << endl;
        return false;
    }
    string hash = sha1OfBufferEVP(buffer, totalRead);

    if (!verifyBlockWithTracker(gid, fileName, chunkIndex, hash)) {
        cerr << "Chunk " << chunkIndex << " from " << seeder << " failed verification.\n";
        return false;
    }

    off_t offset = chunkIndex * PIECE_SIZE;
    pwrite(destFd, buffer, totalRead, offset);

   

    return true;
}


int downLoadFile(int serverFd,string gid,string fileName,string destPath,string payload,ThreadPool& pool){
    timeval start, end;
    gettimeofday(&start, NULL);
    payload += "get_meta_data " + gid + " " + fileName;
    send(serverFd,payload.c_str(),payload.length(),0);
    char buffer[512*1024] = {0};
    int br = read(serverFd, buffer, sizeof(buffer));
    if(br == 0){
        return 0;
    }

    string out = string(buffer);
    if(out.rfind("Unauthorized",0) == 0 || out.rfind("Group",0) == 0 || out.rfind("Current",0) == 0) {
        cerr << out << endl;
        return -1;
    }
    cout << out << endl;

    stringstream ss(out);
    string wrd;
    unordered_map<string,string> mp;
    getline(ss,wrd,'\n');
    string filesize = wrd;
    getline(ss,wrd,'\n');
    string numberOfChunks = wrd;
    vector<string> ipList;

    while(getline(ss,wrd,'\n')){
        stringstream tt(wrd);
        string t;
        tt >> t;
        string ipp = t;
        tt >> t;
        string path = t;

        mp[ipp] = t;
        ipList.push_back(ipp);
    }




    // cout << "FIle size by tracker: " << filesize << endl;
    // cout << "File chunks by tracker: " << numberOfChunks << endl;
    // cout << "seeders list: " << endl;
    // for(auto [a,b]: mp){
    //     cout << a << " " << b << endl;
    // }cout<<endl;

    int destFd = open(destPath.c_str(), O_CREAT | O_WRONLY, 0666);
    if (destFd < 0) {
        cerr << "Error opening destination file\n";
        return -1;
    }

    vector<future<bool>> futures;
    for (int i = 0; i < stoi(numberOfChunks); i++) {
        futures.push_back(pool.enqueue([&, i] {
            bool success = false;
            int attempts = 0;
            string seeder;
            while (!success && attempts < 5) {  // retry up to 5 times
                seeder = ipList[rand() % ipList.size()];
                success = requestChunk(seeder, gid, mp[seeder], i, destFd,fileName,stoll(filesize));
                attempts++;
            }
            if (!success) {
                cerr << "Failed to download chunk " << i << " after retries.\n";
            }else{
                cout << "Downloaded " << i <<"th chunk from " << seeder << endl;
            }
            return success;
        }));
    }
    bool unable = false;
    for (auto &f : futures) {
        if (!f.get()) unable = true;
    }
    if(unable){
        close(destFd);
        return -1;
    }

    close(destFd);

     string fullHash = computeFullFileHash(destPath);
    if (fullHash != fileName) {
        cerr << "Final file verification failed with tracker!\n";
        return -1;
    }

    cout << "File downloaded and verified successfully at " << destPath << endl;
    gettimeofday(&end, NULL);
    double elapsed = (end.tv_sec - start.tv_sec) * 1e6;
    elapsed += (end.tv_usec - start.tv_usec);

    cout << "Execution time: " << elapsed << " microseconds" << endl;
    string p = "";
    p = globalClientIp+":"+globalClientPort;
    p += "\n";
    p += "update_seeder " + gid + " " + fileName + " " + (globalClientIp+":"+globalClientPort) + " " + destPath;
    send(serverFd,p.c_str(),p.length(),0);
    char bufff[1024];
    int brr = read(serverFd,bufff,sizeof(bufff));
    return 1;

}
int main(int arglen,char* args[]){
    if(arglen != 3){
        cerr << "Invalid arguments\n";
        return 1;
    }
    const char* infoPath = args[2];
    
    int infoFd = open(infoPath,O_RDONLY);
    if(infoFd == -1){
        cerr << "Error opening Tracker info file\n";
        return 1;
    }
    char infoBuff[4096];
    ssize_t bytesRead = read(infoFd,infoBuff,4096);
    vector<string> ipp;
    string x = "";
    for(int k=0;k<bytesRead;k++){
        char t = infoBuff[k];
        if(t == '\n'){
            ipp.push_back(x);
            x="";
        }else{
            x += t;
        }
    }
    ipp.push_back(x);
    string x1 = ipp[0],x2 = ipp[1];
    int colPos = x1.find(':');
    if(colPos == string::npos){
        cerr << "Invalid Tracker info file\n";
        return 1;
    }
    string ip1 = x1.substr(0,colPos);
    int port1;
    try
    {
        string portStr = x1.substr(colPos+1);
        port1 = stoi(portStr);
    }
    catch(const std::exception& e)
    {
        cerr << "Invalid Tracker info file\n";
        return 1;
    }
    colPos = x2.find(':');
    if(colPos == string::npos){
        cerr << "Invalid Tracker info file\n";
        return 1;
    }
    string ip2 = x2.substr(0,colPos);
    int port2;
    try
    {
        string portStr = x2.substr(colPos+1);
        port2 = stoi(portStr);
    }
    catch(const std::exception& e)
    {
        cerr << "Invalid Tracker info file\n";
        return 1;
    }
    globalIp1 = ip1,globalIp2= ip2;
    globalPort1 = port1,globalPort2 = port2;
    int trackerNo=0;
    int serverFd = connectTracker(ip1,port1);
    if(serverFd != -1){
        cout << "COnnected to tracker 1 on ip : " << ip1 <<" and port : " << port1 << endl;
        trackerNo = 1;
    }else{
        serverFd = connectTracker(ip2,port2);
        if(serverFd != -1){
            cout << "COnnected to tracker 2 on ip : " << ip2 <<" and port : " << port2 << endl;
            trackerNo = 2;
        }else{
            cout << "Both tracker were unable to connect\n";
            return 1;
        }
    }
    ThreadPool pool(10);
    bool prevMessage = false;
    string prev = "";

    string clientIpString = args[1];
    char* ipLex = strtok(strdup(clientIpString.c_str()),":");
    string clientIp = string(ipLex);
    globalClientIp = clientIp;
    ipLex = strtok(NULL,":");
    string clientPort = string(ipLex);
    globalClientPort = clientPort;
    thread seederThread(startSeederServer, clientIp, stoi(clientPort));
    seederThread.detach();
    while(true){
        string mess;
        if(!prevMessage){
            getline(cin,mess);
        }else{
            mess = prev;
            prev = "";
            prevMessage = false;
        }
        if(mess == "exit")break;
        if(trackerNo == 0){
            close(serverFd);
            serverFd = connectTracker(ip1,port1);
            if(serverFd != -1){
                cout << "Connected to tracker 1 on ip : " << ip1 <<" and port : " << port1 << endl;
                trackerNo = 1;
            }else{
                serverFd = connectTracker(ip2,port2);
                if(serverFd != -1){
                    cout << "Connected to tracker 2 on ip : " << ip2 <<" and port : " << port2 << endl;
                    trackerNo = 2;
                }else{
                    cout << "Both tracker were unable to connect\n";
                    return 1;
                }
            }
        }
        string payload = "";
        payload = clientIp+":"+clientPort;
        payload += "\n";
        if((mess.find("upload_file") == 0)){
            stringstream ss(mess);
            string word;
            ss >> word;
            ss >> word;
            string gid = word;
            ss >> word;
            string filePath = word;
            string blockHash;
            string fullHash;
            int fileSize;

            if(createFileHash(filePath,blockHash,fullHash,fileSize)){
                payload += "upload_file "+gid + "\n";
                // cout << "Block Hash: " << blockHash << endl;
                // cout << "Full hash: " << fullHash << endl;
                payload += blockHash + "\n" + fullHash + "\n" + to_string(fileSize) + "\n" + filePath;
            }
            
            
        }
        else if((mess.find("download_file") == 0)){
            stringstream ss(mess);
            string word;
            ss >> word;
            ss >> word;
            string gid = word;
            ss >> word;
            string fileName = word;
            ss >> word;
            string destPath = word;
            int status = downLoadFile(serverFd,gid,fileName,destPath,payload,pool);
            if(status == 0){
                trackerNo = 0;
                prevMessage = true;
                prev = mess;

                cout << "Tracker disconnected. Trying to connect with other tracker\n";
            }
            continue;
        }
        else{
            payload += mess;
        }
        send(serverFd,payload.c_str(),payload.length(),0);
        char buffer[64*1024] = {0};
        int br = read(serverFd, buffer, 1024);
        if(br == 0){
            trackerNo = 0;
            prevMessage = true;
            prev = mess;

            cout << "Tracker disconnected. Trying to connect with other tracker\n";

            continue;

        }
        cout << "Tracker reply: " << buffer << endl;
    }
    close(serverFd);
    return 0;
}