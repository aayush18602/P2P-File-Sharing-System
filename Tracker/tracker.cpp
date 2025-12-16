#include<iostream>
#include <unistd.h>
#include <fcntl.h>
#include <sys/socket.h> 
#include <netinet/in.h>
#include <thread>
#include <vector>
#include <cstring>
#include <arpa/inet.h>
#include <sys/ioctl.h> 
#include <unordered_map>
#include <map>
#include <sstream> 
using namespace std;
bool isPeerConnected = false;
bool dataSync = false;
unordered_map<string,string> users;
unordered_map<string,string> session;
unordered_map<string,vector<string>> groups;
unordered_map<string,vector<string>> pending;
unordered_map<string,vector<string>> downloads;

struct MetaData{
    vector<string> blocks;
    string fileSize;
    int numberOfChunks;

    MetaData(){

    }

    MetaData(vector<string> a,string b,int c){
        blocks = a;
        fileSize = b;
        numberOfChunks = c;
    }
};
map<pair<string,string>,MetaData> blocks;
map<pair<string,string>,vector<pair<string,string>>> seeders;
int peerFd = -1;

vector<string> commandParser(string cmd){
    vector<string> ans;
    string t="";
    for(int i=0;i<cmd.size();i++){
        if(cmd[i] != ' '){
            t += cmd[i];
        }else{
            ans.push_back(t);
            t="";
        }
    }
    if(t.size() > 0){
        ans.push_back(t);
    }
    return ans;
}

void sendInvalidCommand(int fd){
    send(fd, "Invalid command", 15, 0);
}
void removeUser(string targetIpPort) {
    for (auto it = seeders.begin(); it != seeders.end(); ) {
        auto &vec = it->second;

        for (auto vit = vec.begin(); vit != vec.end(); ) {
            if (vit->first == targetIpPort) {
                vit = vec.erase(vit);
            } else {
                ++vit;
            }
        }

        if (vec.empty()) {
            blocks.erase(it->first);
            it = seeders.erase(it);
        } else {
            ++it;
        }
    }
}
void removeSeederFromGroup(string groupId,string targetIpPort) {
    for (auto it = seeders.begin(); it != seeders.end(); ) {
        const auto &key = it->first;

        if (key.first == groupId) {
            auto &vec = it->second;

            for (auto vit = vec.begin(); vit != vec.end(); ) {
                if (vit->first == targetIpPort) {
                    vit = vec.erase(vit);
                } else {
                    ++vit;
                }
            }

            if (vec.empty()) {
                blocks.erase(key);        // remove from blocks
                it = seeders.erase(it);   // erase from seeders safely
                continue;                 // skip ++it since erase gives next
            }
        }

        ++it;
    }
}



void sendToPeer(string msg) {
    if (peerFd != -1) {
        int sent = send(peerFd, msg.c_str(), msg.length(), 0);
        if (sent == -1) {
            cerr << "Unable to send it to peer\n";
            peerFd = -1;
        }
    } else {
        cerr << "Peer not connected, message not forwarded\n";
    }
}

string createUser(string uname,string pass){
    if(users.find(uname) != users.end()){
        return "User already exists";
    }
    users[uname] = pass;
    return "User Created Successfully";
}
string login(string uname,string pass,string header){
    if(session.find(header) != session.end()){
        return "Already logged In";
    }
    if(users.find(uname) == users.end()){
        return "User does not exist";
    }
    if(users[uname] != pass){
        return "Invalid password";
    }
    session[header] = uname;
    return "Logged In Successfully";
}

string createGroup(string groupId,string header){
    if(session.find(header) == session.end()){
        return "UnAuthorized Command. Please logIn to use this command";
    }
    if(groups.find(groupId) != groups.end()){
        return "Group Id Already exists";
    }
    string user = session[header];
    groups[groupId] = {user};
    return "Group Created Successfully";
}

string joinGroup(string groupId,string header){
    if(session.find(header) == session.end()){
        return "Unauthorized Command. Please logIn to use this command";
    }
    if(groups.find(groupId) == groups.end()){
        return "Group Id does not exists";
    }
    vector<string> users = groups[groupId];
    string uname = session[header];

    for(string user:users){
        if(user == uname){
            return "User already part of the group";
        }
    }

    vector<string> pendingUsers = pending[groupId];
    for(string user: pendingUsers){
        if(user == uname){
            return "Request already sent previously";
        }
    }
    pending[groupId].push_back(uname);
    return "Request sent to join the group";
}

string leaveGroup(string groupId,string header){
    if(session.find(header) == session.end()){
        return "Unauthorized Command. Please logIn to use this command";
    }
    if(groups.find(groupId) == groups.end()){
        return "Group Id does not exists";
    }
    vector<string> users = groups[groupId];
    string uname = session[header];

    int index = -1;
    for(int i=0;i<users.size();i++){
        if(users[i] == uname){
            index = i;
            break;
        }
    }
    if(index != -1){
        users.erase(users.begin()+index);
        if(users.size() != 0)
        {
            groups[groupId] = users;
        }else{
            groups.erase(groupId);
            pending.erase(groupId);
        }
        removeSeederFromGroup(groupId,header);
        return "Left the group Successfully";
    }else{
        return "User not part of the group";
    }
}

string listGroups(string header){
    if(session.find(header) == session.end()){
        return "Unauthorized Command. Please logIn to use this command";
    }
    string output = "Available Groups in System: ";
    for(auto x:groups){
        output += (x.first)+",";
    }
    output.pop_back();
    return output;
}
string listRequests(string groupId,string header){
    if(session.find(header) == session.end()){
        return "Unauthorized Command. Please logIn to use this command";
    }
    if(groups.find(groupId) == groups.end()){
        return "Group Id does not exists";
    }
    string uname = session[header];
    vector<string> usrs = groups[groupId];
    string owner = usrs[0];
    if(uname != owner){
        return "Unauthorized Command. Only Group Owner is allowed to execute the command";
    }
    vector<string> users = pending[groupId];
    if(users.size() == 0){
        return "No Pending Requests";
    }
    string output = "Pending Join Request: ";
    for(string user: users){
        output += (user + ",");
    }
    output.pop_back();
    return output;
}

string acceptRequest(string groupId,string uid,string header){
    if(session.find(header) == session.end()){
        return "Unauthorized Command. Please logIn to use this command";
    }
    if(groups.find(groupId) == groups.end()){
        return "Group Id does not exists";
    }
    string uname = session[header];
    vector<string> usrs = groups[groupId];
    string owner = usrs[0];
    if(uname != owner){
        return "Unauthorized Command. Only Group Owner is allowed to execute the command";
    }
    vector<string> users = pending[groupId];
    int index = -1;
    for(int i=0;i<users.size();i++){
        if(uid == users[i]){
            index = i;
            break;
        }
    }
    if(index == -1){
        return "Given User does not exists in Pending Requests";
    }
    users.erase(users.begin()+index);
    pending[groupId] = users;
    groups[groupId].push_back(uid);
    return "Accepted given user into the group";
}
string logout(string header){
    if(session.find(header) == session.end()){
        return "Unauthorized Command. Please logIn to use this command";
    }
    removeUser(header);
    session.erase(header);
    downloads.erase(header);
    return "Logged Out Successfully";
}

void printMetaData(){
    cout << "Metadata map contains below now: " << endl;
    for(auto [a,b]:blocks){
        cout << "Group Id and fileName : " << a.first << " , " << a.second << endl;
        cout << "CHunks hash are below : " << endl;
        for(string tf: b.blocks){
            cout << tf <<" , ";
        }cout << endl;
        cout << "File size: " << b.fileSize << endl;
    }

    cout << "Seeders list below : " << endl;
    for(auto [a,b]: seeders){
        cout << "Group Id and fileName : " << a.first << " , " << a.second << endl;
        cout << "Seeder and filePath\n";
        for(auto tf: b){
            cout << "{ " << tf.first <<" , " << tf.second <<" } , ";
        }cout << endl;
    }
}

string uploadFile(string header,string mess){
    if(session.find(header) == session.end()){
        return "Unauthorized Command. Please logIn to use this command";
    }
    stringstream ss(mess);
    vector<string> metaData;
    string temp;

    while(getline(ss,temp,'\n')){
        metaData.push_back(temp);
    }

    string gid;
    for(int i=0;i<metaData[0].length();i++){
        if(metaData[0][i] == ' '){
            gid = "";
        }else{
            gid += metaData[0][i];
        }
    }
    vector<string> users = groups[gid];
    string uname = session[header];
    bool flag = false;

    for(string user:users){
        if(user == uname){
            flag = true;
            break;
        }
    }
    if(!flag){
        return "Current User not part of the group";
    }
    string blockHash = metaData[1],fileHash = metaData[2],fsize = metaData[3],filePath = metaData[4];

    // cout << "Group Id: " << gid << endl;
    // cout << "Block hash from client: " << blockHash << endl;
    // cout << "File hash from client: " << fileHash << endl;

    if(groups.find(gid) == groups.end()){
        return "Group Id does not exists";
    }

    if(seeders.find({gid,fileHash}) != seeders.end()){
        return "File already exists";
    }

    stringstream blockss(blockHash);
    string tss;
    vector<string> blocksVec;
    while(getline(blockss,tss,' ')){
        blocksVec.push_back(tss);
    }
    MetaData obj(blocksVec,fsize,blocksVec.size());
    blocks[{gid,fileHash}] = obj;
    seeders[{gid,fileHash}].push_back({header,filePath});


    printMetaData();

    


    return "File Uploaded to group Successfully with Filename: " + fileHash;
}

string getMetaData(string header,string groupId,string fileName){
    if(session.find(header) == session.end()){
        return "Unauthorized Command. Please logIn to use this command";
    }
    if(seeders.find({groupId,fileName}) == seeders.end()){
        return "Group Id or Filename doesnt exists";
    }
    vector<string> users = groups[groupId];
    string uname = session[header];
    bool flag = false;

    for(string user:users){
        if(user == uname){
            flag = true;
            break;
        }
    }
    if(!flag){
        return "Current User not part of the group";
    }
    
    vector<pair<string,string>> list = seeders[{groupId,fileName}];
    MetaData obj = blocks[{groupId,fileName}];
    string output = "";
    output += obj.fileSize + "\n" + to_string(obj.numberOfChunks) + "\n";
    for(int i=0;i<list.size();i++){
        string t = list[i].first  + " " + list[i].second;
        output += t;
        if(i != list.size()-1){
            output += "\n";
        }
    }
    return output;
}

string getBlockStatus(string groupId,string fileName,int chunkNum,string hash){
    MetaData obj = blocks[{groupId,fileName}];
    vector<string> blks = obj.blocks;
    return (blks[chunkNum] == hash) ? "Verified" : "Unverified";
}

string getFilesFromGid(string groupId,string header){
    if(session.find(header) == session.end()){
        return "Unauthorized Command. Please logIn to use this command";
    }
    string output = "";
    for(auto [a,b]: seeders){
        if(a.first == groupId){
            output += (a.second+"\n");
        }
    }
    if(output.length() > 0)output.pop_back();
    else return "No files uploaded";
    return output;
}

string stopShare(string groupId,string fileName,string header){
    if(session.find(header) == session.end()){
        return "Unauthorized Command. Please logIn to use this command";
    }

    vector<pair<string,string>> clients = seeders[{groupId,fileName}];
    int index = -1;
    for(int i=0;i<clients.size();i++){
        if(clients[i].first == header){
            index = i;
            break;
        }
    }
    if(index != -1){
        clients.erase(clients.begin()+index);
    }
    seeders[{groupId,fileName}] = clients;
    if(clients.size() == 0){
        seeders.erase({groupId,fileName});
        blocks.erase({groupId,fileName});
    }

    return "Stopped Sharing";
}

void stopSharePeer(string groupId,string fileName,string header){

    vector<pair<string,string>> clients = seeders[{groupId,fileName}];
    int index = -1;
    for(int i=0;i<clients.size();i++){
        if(clients[i].first == header){
            index = i;
            break;
        }
    }
    if(index != -1){
        clients.erase(clients.begin()+index);
    }
    seeders[{groupId,fileName}] = clients;
    if(clients.size() == 0){
        seeders.erase({groupId,fileName});
        blocks.erase({groupId,fileName});
    }

}

string showDownloads(string header){
    if(session.find(header) == session.end()){
        return "Unauthorized Command. Please logIn to use this command";
    }

    vector<string> dnlds = downloads[header];
    string out = "";
    for(string dnd: dnlds){
        out += (dnd + ",");
    }
    if(out.length() > 0)out.pop_back();
    else{
        return "No downloads as of now";
    }
    return out;
}



int findInSeeders(vector<pair<string,string>> clients,string ipp){
    for(int i=0;i<clients.size();i++){
        pair<string,string> client = clients[i];
        if(client.first == ipp){
            return i;
        }
    }
    return -1;
}

string updateSeeder(string cmd){
    vector<string> commands = commandParser(cmd);
    string groupId = commands[1];
    string fileName = commands[2];
    string ipp = commands[3];
    string path = commands[4];
    string header = "";

    header = commands[5];
    vector<pair<string,string>> clients = seeders[{groupId,fileName}];
    int index = findInSeeders(clients,ipp);
    if(index == -1){
        clients.push_back({ipp,path});
        if(header.length() > 0){
            downloads[header].push_back(fileName);
        }
    }else{
        clients[index] = {ipp,path};
    }
    seeders[{groupId,fileName}] = clients;
    return "Added Seeder";
}

void addNewUserToGroup(string groupId,string uname){
    groups[groupId] = {uname};
}

void addUserToPending(string groupId,string uname){
    pending[groupId].push_back(uname);
}

void removeUserFromGroup(string groupId,string uname){
    vector<string> users = groups[groupId];
    int index = -1;
    for(int i=0;i<users.size();i++){
        if(users[i] == uname){
            index = i;
            break;
        }
    }
    if(index != -1){
        users.erase(users.begin()+index);
        if(users.size() != 0)
        {
            groups[groupId] = users;
        }else{
            groups.erase(groupId);
            pending.erase(groupId);
            removeSeederFromGroup(groupId,uname);
        }
    }
}

void justAcceptTheRequest(string groupId,string uid){
   vector<string> users = pending[groupId];
    int index = -1;
    for(int i=0;i<users.size();i++){
        if(uid == users[i]){
            index = i;
            break;
        }
    }
    if(index == -1){
        return;
    }
    users.erase(users.begin()+index);
    pending[groupId] = users;
    groups[groupId].push_back(uid);
}
void uploadFilePeer(string mess){
    stringstream ss(mess);
    vector<string> metaData;
    string temp;

    while(getline(ss,temp,'\n')){
        metaData.push_back(temp);
    }

    string gid;
    for(int i=0;i<metaData[0].length();i++){
        if(metaData[0][i] == ' '){
            gid = "";
        }else{
            gid += metaData[0][i];
        }
    }
    string blockHash = metaData[1],fileHash = metaData[2],fsize = metaData[3],filePath = metaData[4];
    string header = metaData[5];


    stringstream blockss(blockHash);
    string tss;
    vector<string> blocksVec;
    while(getline(blockss,tss,' ')){
        blocksVec.push_back(tss);
    }

    MetaData obj(blocksVec,fsize,blocksVec.size());
    blocks[{gid,fileHash}] = obj;
    seeders[{gid,fileHash}].push_back({header,filePath});


    printMetaData();

    
}


void peerExecuter(string cmd){
    if(cmd.rfind("create_user",0) == 0){
        vector<string> commands = commandParser(cmd);
        string uname = commands[1];
        string pass = commands[2];

        createUser(uname,pass);
    }
    else if(cmd.rfind("create_group",0) == 0){
        vector<string> commands = commandParser(cmd);
        string groupId = commands[1];
        string user = commands[2];

        addNewUserToGroup(groupId,user);
    }
    else if(cmd.rfind("join_group",0) == 0){
        vector<string> commands = commandParser(cmd);
        string groupId = commands[1];
        string user = commands[2];

        addUserToPending(groupId,user);
    }
    else if(cmd.rfind("leave_group",0) == 0){
        vector<string> commands = commandParser(cmd);
        string groupId = commands[1];
        string user = commands[2];

        removeUserFromGroup(groupId,user);
    }
    else if(cmd.rfind("accept_request",0) == 0){
        vector<string> commands = commandParser(cmd);
        string groupId = commands[1];
        string uid = commands[2];

        justAcceptTheRequest(groupId,uid);
    }
    else if(cmd.rfind("upload_file",0) == 0){
        uploadFilePeer(cmd);
    }
    else if(cmd.rfind("update_seeder",0) == 0){
        updateSeeder(cmd);
    }
    else if(cmd.rfind("stop_share",0) == 0){
        vector<string> commands = commandParser(cmd);
        string groupId = commands[1];
        string fileName = commands[2];
        string header = commands[3];

        stopSharePeer(groupId,fileName,header);
        
    }
}

void executeCommand(string cmd,string header="",int fd=-1){
    vector<string> commands;
    if(cmd.rfind("create_user",0) == 0){
        commands = commandParser(cmd);
        if(commands.size() != 3 && fd != -1){
            sendInvalidCommand(fd);
        }else{
            string uname = commands[1];
            string pass = commands[2];

            string output = createUser(uname,pass);
            if(fd != -1)send(fd, output.c_str(), output.length(), 0);
            sendToPeer(cmd);
        }
    }else if(cmd.rfind("login",0) == 0){
        commands = commandParser(cmd);
        if(commands.size() != 3 && fd != -1){
            sendInvalidCommand(fd);
        }else{
            string uname = commands[1];
            string pass = commands[2];
            string output = login(uname,pass,header);
            if(fd != -1)send(fd, output.c_str(), output.length(), 0);
        }
    }else if(cmd.rfind("create_group",0) == 0){
        commands = commandParser(cmd);
        if(commands.size() != 2 && fd != -1){
            sendInvalidCommand(fd);
            
        }else{
            string groupId = commands[1];
            string output = createGroup(groupId,header);
            if(fd != -1)send(fd, output.c_str(), output.length(), 0);
            if(output == "Group Created Successfully"){
                sendToPeer("create_group "+groupId+" "+session[header]);
            }
            
        }
    }
    else if(cmd.rfind("join_group",0) == 0){
        commands = commandParser(cmd);
        if(commands.size() != 2 && fd != -1){
            sendInvalidCommand(fd);
            
        }else{
            string groupId = commands[1];
            string output = joinGroup(groupId,header);
            if(fd != -1)send(fd, output.c_str(), output.length(), 0);
            if(output == "Request sent to join the group"){
                sendToPeer("join_group "+groupId+" "+session[header]);
            }
        }
    }else if(cmd.rfind("leave_group",0) == 0){
        commands = commandParser(cmd);
        if(commands.size() != 2 && fd != -1){
            sendInvalidCommand(fd);
            
        }else{
            string groupId = commands[1];
            string output = leaveGroup(groupId,header);
            if(fd != -1)send(fd, output.c_str(), output.length(), 0);
            if(output == "Left the group Successfully"){
                sendToPeer("leave_group "+groupId+" "+session[header]);
            }
        }
    }else if(cmd.rfind("list_groups",0) == 0){
        commands = commandParser(cmd);
        if(commands.size() != 1 && fd != -1){
            sendInvalidCommand(fd);
            
        }else{
            string output = listGroups(header);
            if(fd != -1)send(fd, output.c_str(), output.length(), 0);
        }
    }else if(cmd.rfind("list_requests",0) == 0){
        commands = commandParser(cmd);
        if(commands.size() != 2 && fd != -1){
            sendInvalidCommand(fd);
            
        }else{
            string groupId = commands[1];
            string output = listRequests(groupId,header);
            if(fd != -1)send(fd, output.c_str(), output.length(), 0);
        }
    }else if(cmd.rfind("accept_request",0) == 0){
        commands = commandParser(cmd);
        if(commands.size() != 3 && fd != -1){
            sendInvalidCommand(fd);
            
        }else{
            string groupId = commands[1];
            string uid = commands[2];
            string output = acceptRequest(groupId,uid,header);
            if(fd != -1)send(fd, output.c_str(), output.length(), 0);
            if(output == "Accepted given user into the group"){
                sendToPeer("accept_request "+groupId+" "+uid);
            }
        }
    }else if(cmd.rfind("logout",0) == 0){
        commands = commandParser(cmd);
        if(commands.size() != 1 && fd != -1){
            sendInvalidCommand(fd);
        }
        else{
            string output = logout(header);
            if(fd != -1)send(fd, output.c_str(), output.length(), 0);
        }
    }else if(cmd.rfind("upload_file",0) == 0){
        
        string output = uploadFile(header,cmd);
        if(fd != -1)send(fd, output.c_str(), output.length(), 0);
        if(output.rfind("File Uploaded to group Successfully",0) == 0){
            sendToPeer(cmd + "\n" + header);
        }
    }
    else if(cmd.rfind("get_meta_data",0) == 0){
        commands = commandParser(cmd);
        string gid = commands[1];
        string fileName = commands[2];
        string output = getMetaData(header,gid,fileName);
        if(fd != -1)send(fd, output.c_str(), output.length(), 0);
    }
    else if(cmd.rfind("get_block_status",0) == 0){
        commands = commandParser(cmd);
        string gid = commands[1];
        string fileName = commands[2];
        int chunkNUm = stoi(commands[3]);
        string hash = commands[4];
        string output = getBlockStatus(gid,fileName,chunkNUm,hash);
        if(fd != -1)send(fd, output.c_str(), output.length(), 0);
    }

    else if(cmd.rfind("update_seeder",0) == 0){
        string output = updateSeeder(cmd+" " + header);
        if(output == "Added Seeder"){
            sendToPeer(cmd+ " " + header);
        }

        if(fd != -1)send(fd, " ", 1, 0);
    }
    else if(cmd.rfind("list_files",0) == 0){
        commands = commandParser(cmd);
        if(commands.size() != 2){
            sendInvalidCommand(fd);
        }else{
            string gid = commands[1];
            string output = getFilesFromGid(gid,header);
            if(fd != -1)send(fd, output.c_str(), output.length(), 0);
        }
    }
    else if(cmd.rfind("stop_share",0) == 0){
        commands = commandParser(cmd);
        if(commands.size() != 3){
            sendInvalidCommand(fd);
        }else{
            string gid = commands[1];
            string fileName = commands[2];
            string output = stopShare(gid,fileName,header);
            if(output == "Stopped Sharing"){
                sendToPeer(cmd + " " + header);
            }
            if(fd != -1)send(fd, output.c_str(), output.length(), 0);
        }
    }
    else if(cmd.rfind("show_downloads",0) == 0){
        commands = commandParser(cmd);
        if(commands.size() != 1){
            sendInvalidCommand(fd);
        }else{
            string output = showDownloads(header);
            if(fd != -1)send(fd, output.c_str(), output.length(), 0);
        }
    }
    else{
       if(fd != -1) sendInvalidCommand(fd);
       
    }
}

void clientHandler(int fd) {
    char buff[1024*1024];
    while (true) {
        memset(buff, 0, sizeof(buff));
        int bytesRead = read(fd, buff, sizeof(buff));

        if (bytesRead <= 0) {
            close(fd);
            break;
        }
        string xx = string(buff);
        if(xx == "I_AM_CLIENT"){
            continue;
        }

        cout << "Received: " << xx << endl;
        // char* lexx = strtok(buff,"\n");
        // string header = string(lexx);
        // lexx = strtok(NULL,"\n");

        if(xx.rfind("get_block_status",0) == 0){
            stringstream ss(xx);
            string line;
            while (getline(ss, line)) {
                if (line.empty()) continue;
                cout << "Received: " << line << endl;
                vector<string> commands = commandParser(line);
                string gid = commands[1];
                string fileName = commands[2];
                int chunkNUm = stoi(commands[3]);
                string hash = commands[4];
                string output = getBlockStatus(gid,fileName,chunkNUm,hash);
                if(fd != -1)send(fd, output.c_str(), output.length(), 0);
            }
            continue;
        }

        int pos = xx.find('\n');
        string header = xx.substr(0,pos);
        string lexx = xx.substr(pos+1);

        executeCommand(lexx,header,fd);
        
        // if(valid)sendToPeer(header+","+string(lexx));

        // string reply = "Reply from server to client message : ";
        // send(fd, reply.c_str(), reply.length(), 0);
    }
}

void loadUserData(){
    
}
void peerListener() {
    char buff[512*1024];
    while (true) {
        memset(buff, 0, sizeof(buff));
        int bytesRead = read(peerFd, buff, sizeof(buff));
        if (bytesRead <= 0) {
            cerr << "Peer disconnected\n";
            close(peerFd);
            peerFd = -1;
            break;
        }
        string s = string(buff);
        if(s != "I_AM_TRACKER"){
            cout << "Received from peer : " << s << endl;
            peerExecuter(s);

        }

        // Process or store this message just like a client message
    }
}




void connectToPeer(string peerIp,int peerPort,int trackerNo){
    
    struct sockaddr_in peeraddress;
    peeraddress.sin_family = AF_INET; 
    peeraddress.sin_port = htons(peerPort);
    if(inet_pton(AF_INET, peerIp.c_str(), &peeraddress.sin_addr) <= 0){
        perror("Invalid IP Address or connection failed");
        return;
    }
    while(true){
        peerFd = socket(AF_INET,SOCK_STREAM,0);
        if(connect(peerFd, (struct sockaddr*)&peeraddress, sizeof(peeraddress)) == 0){
            cout << "Peer connected on port => " << peerPort << endl;
            string handshake = "I_AM_TRACKER";
            send(peerFd, handshake.c_str(), handshake.size(), 0);
            thread(peerListener).detach();
            break;
        }
        close(peerFd);
        sleep(2);
    }
    
}

int main(int arglen,char* args[]){

    // cout << "Arglen => " << arglen << endl;
    // for(int i=0;i<arglen;i++){
    //     cout << args[i] << " ";
    // }cout << endl;
    if(arglen != 3){
        cerr << "Invalid arguments\n";
        return 1;
    }
    const char* infoPath = args[1];
    int trackerNo;
    try
    {
        trackerNo = stoi(args[2]);
    }
    catch(const exception& e)
    {
        cerr << "Invalid arguments\n";
        return 1;
    }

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
    
    // cout << "MY and peer IP and port\n";
    // cout << myIp << " " << myPort << endl;
    // cout << peerIp << " " << peerPort << endl;
    // cout << "Tracker no = " << trackerNo << endl;
    string myIp,peerIp;
    int myPort,peerPort;
    if(trackerNo == 1){
        myIp = ip1;
        myPort = port1;
        peerIp = ip2;
        peerPort = port2;
    }else if(trackerNo == 2){
        myIp = ip2;
        myPort = port2;
        peerIp = ip1;
        peerPort = port1;
    }else{
        cerr << "Invalid tracker Number\n";
        return 1;
    }
    
    
    int trackerFd;
    struct sockaddr_in address;

    trackerFd = socket(AF_INET,SOCK_STREAM,0);
    if(trackerFd == 0){
        perror("Tracker Socket failed");
        return 1;
    }
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = INADDR_ANY;   
    address.sin_port = htons(myPort); 
    int opt = 1;
    if (setsockopt(trackerFd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt))) {
        perror("setsockopt");
        return 1;
    }
    int bid = bind(trackerFd, (struct sockaddr*)&address, sizeof(address));
    if(bid < 0){
        perror("Could not bind IP and port to tracker");
        return 1;
    }
    listen(trackerFd,20);
    cout << "Tracker running\n";
    
    thread(connectToPeer,peerIp,peerPort,trackerNo).detach();
    while(true){
        socklen_t clientAddressLength = sizeof(address);
        int newFd = accept(trackerFd,(struct sockaddr*)&address,&clientAddressLength);
        if(newFd < 0){
            perror("Tracker unable to accept response from Client");
            return 1;
        }
        char testByte;
        int peeked = recv(newFd, &testByte, 1, MSG_PEEK);
        if (peeked > 0) {
            char buffer[20] = {0};
            recv(newFd, buffer, 12, MSG_PEEK);
            if (strncmp(buffer, "I_AM_TRACKER", 12) == 0) {
                cout << "Accepted connection from peer tracker\n";
                peerFd = newFd;
                thread(peerListener).detach();
                continue;
            }

            char buffer2[20] = {0};
            recv(newFd, buffer2, 11, MSG_PEEK);
            if (strncmp(buffer2, "I_AM_CLIENT", 11) == 0) {
                read(newFd, buffer2, 11);
                thread(clientHandler, newFd).detach();
            }
        }
        
    }
    
    close(infoFd);
    return 0;
}