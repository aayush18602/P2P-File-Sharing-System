# Peer to Peer Distributed File Sharing System

A **distributed tracker system** with two trackers that maintain synchronization between each other and handle multiple client connections. Clients can create users, log in, create/join/leave groups, and view/manage group membership. Also allows clients to share Files between groups. Use Multiple clients to download chunks of file and each chunk is verified via SHA1 hash of that file. Also whole file is verified using SHA1 of the whole file. If one tracker fails, clients automatically switches to the other tracker.

---

## 📌 Features

- **Dual Tracker Setup**  
  - Two trackers maintain user, group, and pending request data.  
  - Synchronization between trackers using a simple custom protocol.  
- **Client Support**  
  - Client can connect to whichever tracker is available.  
  - Automatically fails over to the other tracker if the connected tracker disconnects.  
- **User Management**  
  - `create_user <username> <password>`  
  - `login <username> <password>`  
  - `logout`  
- **Group Management**  
  - `create_group <groupId>`  
  - `join_group <groupId>`  
  - `leave_group <groupId>`  
  - `list_groups`  
  - `list_requests <groupId>`  
  - `accept_request <groupId> <username>`  

- **File Operations**  
  - `upload_file <groupId> <filePath>`  
  - `list_files <groupId>`  
  - `download_file <groupId> <fileName> <destPath>`   
  - `show_downloads`  
  - `stop_share <groupId> <fileName>` 

---

## 🏗 Architecture

 - Tracker 1 and Tracker 2 connects with each other. Whatever command client sends it gets executed in Tracker 1 and if the command is successfully executed on Tracker 1 it will 
 send that same command to Tracker 2 such that tracker 2 updates itself and gets synchronized.
 - When Tracker 1 goes down clients automatically connexts to Tracker 2 and now Tracker 2 will act as primary tracker
 - On Each Client and Tracker connection a seperate thread is run in background mode and there we listen any message received from Client/Tracker.
 - For File sharing mechanism, clients calculates sha1 of each chunks and whole file and updates the MetaData to tracker.
 - The MetaData contains filesize,number of chunks, list of block hashes, seeder list which contains IP Addresses and ports. It also contains the location where the file is stored for a particular seeder
 - When other client needs a certain file, it can get MetaData and then parallely call chunks from the list of seeders. Randomised algorithm is used such that any random seeder is chosen for a particular chunk and that particular chunk is fetched from seeder. SHA1 of that chunk is verified and the data is written on destination path.
 - Threadpool is created with 10 worker threads to achieve parallelism.
 - Once whole file is downloaded, the particular client gets added to seeder list of that particular file

 ## Assumptions

 - Tracker 1 and Tracker 2 both starts before the clients connects.
 - If any Tracker goes down it will not become up again

 ## ⚙️ Prerequisites and Installation

- Linux-based environment (tested on Ubuntu)
- `g++` for compilation
- Basic knowledge of sockets and threads
- Open SSL for calculating sha1 of file
- To install OpenSSL : 
```bash 
sudo apt install openssl libssl-dev
```

---

## 🔧 Build Instructions

```bash
# Compile tracker
cd Tracker/
make

# Compile client
cd Client/
make
```

---

## Report
Please refer report attached in this repository for High level System Overview and Performance Report