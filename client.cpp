// client.cpp
// Build: g++ client.cpp -o client

#include <iostream>
#include <string>
#include <unistd.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <fstream>
#include <cstring>
#include <netinet/in.h>
#include <sys/types.h>

using namespace std;


// creating socket at client Side
int sock=-1;

// Adre
struct sockaddr_in addr;

bool readN(int s,char *buf,long long n){
    long long total=0;
    while(total<n){
        long long r=recv(s,buf+total,(size_t)(n-total),0);
        if(r<=0){
            return false;
        }
        total+=r;
    }
    return true;
}

bool sendN(int s,const char *buf,long long n){
    long long total=0;
    while(total<n){
        long long sent=send(s,buf+total,(size_t)(n-total),0);
        if(sent<=0){
            return false;
        }
        total+=sent;
    }
    return true;
}

// read a single-line header terminated by '\n'
bool readLine(int s,string &out){
    out.clear();
    char c;
    while(true){
        ssize_t r=recv(s,&c,1,0);
        if(r<=0){
            return false;
        }
        if(c=='\n'){
            break;
        }
        out.push_back(c);
        if(out.size()>8192){
            break;
        }
    }
    return true;
}

string sanitize(const string &k){
    string r;
    for(char c:k){
        if(c=='\n' || c=='\r'){
            continue;
        }
        if(c==' '){
            r.push_back('_');
        } else {
            r.push_back(c);
        }
    }
    return r;
}

void upload(){
    cin.ignore(numeric_limits<streamsize>::max(),'\n');

    string priv_s,type_s,key_s,path_s;
    cout<<"Private? (1/0): ";
    getline(cin,priv_s);
    if(priv_s!="0" && priv_s!="1"){
        cout<<"Invalid private flag. Use 1 or 0.\n";
        return;
    }

    cout<<"Type of file: ";
    getline(cin,type_s);
    if(type_s.empty()){
        type_s="unknown";
    }

    cout<<"Keywords (can contain spaces): ";
    getline(cin,key_s);
    string key=sanitize(key_s);

    cout<<"Enter local path: ";
    getline(cin,path_s);

    ifstream f(path_s,ios::binary|ios::ate);
    if(!f.is_open()){
        cout<<"Cannot open file: "<<path_s<<"\n";
        return;
    }

    long long size=f.tellg();
    f.seekg(0);
    if(size<=0){
        cout<<"Empty file or error.\n";
        f.close();
        return;
    }

    string hdr="UPLOAD "+priv_s+" "+type_s+" "+key+" "+to_string(size)+"\n";
    if(!sendN(sock,hdr.c_str(),hdr.size())){
        cout<<"Send header failed\n";
        f.close();
        return;
    }

    const size_t CHUNK=64*1024;
    f.clear();
    f.seekg(0);
    char *buf=new char[CHUNK];
    long long rem=size;
    while(rem>0){
        size_t toread=(size_t)min<long long>(CHUNK,rem);
        f.read(buf,toread);
        streamsize got=f.gcount();
        if(got<=0){
            cout<<"Read file error\n";
            delete[] buf;
            f.close();
            return;
        }
        if(!sendN(sock,buf,got)){
            cout<<"Send file failed\n";
            delete[] buf;
            f.close();
            return;
        }
        rem-=got;
    }
    delete[] buf;
    f.close();

    string resp;
    if(!readLine(sock,resp)){
        cout<<"No response from server\n";
        return;
    }
    cout<<"Server: "<<resp<<endl;
}

void history(){
    string req = "HISTORY\n";
    if (!sendN(sock, req.c_str(), req.size())) { cout << "Send failed\n"; return; }

    string line;
    // Read lines until server sends "END"
    bool any=false;
    while (true) {
        if (!readLine(sock, line)) { cout << "No response\n"; return; }
        if (line == "END") break;
        cout << line << "\n";
        any = true;
    }
    if(!any) cout << "No uploads found.\n";
}

void searchFiles(){
    cin.ignore(numeric_limits<streamsize>::max(), '\n');
    cout << "Enter keyword to search: ";
    string kw;
    getline(cin, kw);
    if (kw.empty()) { cout << "Empty keyword\n"; return; }
    string k2 = sanitize(kw);
    string req = "SEARCH " + k2 + "\n";
    if (!sendN(sock, req.c_str(), req.size())) { cout << "Send failed\n"; return; }

    cout << "Search results:\n";
    string line;
    bool any=false;
    while (true) {
        if (!readLine(sock, line)) { cout << "No response\n"; return; }
        if (line == "END") break;
        cout << line << "\n";
        any=true;
    }
    if(!any) cout << "No results found.\n";
}

void downloadById(){
    cout<<"Enter file_id to download: ";
    int id;
    if(!(cin>>id)){
        cin.clear();
        cin.ignore(numeric_limits<streamsize>::max(),'\n');
        cout<<"Invalid id\n";
        return;
    }

    string req="DOWNLOAD "+to_string(id)+"\n";
    if(!sendN(sock,req.c_str(),req.size())){
        cout<<"Send failed\n";
        return;
    }

    string hdr;
    if(!readLine(sock,hdr)){
        cout<<"No header from server\n";
        return;
    }
    if(hdr.rfind("FILESIZE ",0)==0){
        long long size=atoll(hdr.c_str()+9);
        if(size<=0){
            cout<<"Server reported bad size\n";
            return;
        }
        char *buf=new char[size];
        if(!readN(sock,buf,size)){
            cout<<"File transfer failed\n";
            delete[] buf;
            return;
        }

        string out="downloaded_"+to_string(id);
        ofstream of(out,ios::binary);
        of.write(buf,size);
        of.close();
        delete[] buf;
        cout<<"Saved at: "<<out<<endl;
    } else {
        cout<<"Server: "<<hdr<<endl;
    }
}

void login(){
    cin.ignore(numeric_limits<streamsize>::max(),'\n');
    cout<<"Enter your Username: ";
    string user;
    getline(cin,user);
    cout<<"Enter your Password: ";
    string pass;
    getline(cin,pass);

    string chk="Login_verify "+user+" "+pass+"\n";
    if(!sendN(sock,chk.c_str(),chk.size())){
        cout<<"Send failed\n";
        return;
    }

    string resp;
    if(!readLine(sock,resp)){
        cout<<"No response\n";
        return;
    }

    if(resp=="SUCCESS"){
        cout<<"Logged in successfully.\n";
        while(true){
            cout<<"\n1: upload  2: history  3: search  4: download by id  5: logout\nChoose: ";
            int opt;
            if(!(cin>>opt)){
                cin.clear();
                cin.ignore(numeric_limits<streamsize>::max(),'\n');
                continue;
            }
            if(opt==1){
                upload();
            } else if(opt==2){
                history();
            } else if(opt==3){
                searchFiles();
            } else if(opt==4){
                downloadById();
            } else {
                break;
            }
        }
    } else {
        cout<<"Login failed: "<<resp<<endl;
    }
}

void signup(){
    cin.ignore(numeric_limits<streamsize>::max(),'\n');
    cout<<"Enter desired Username: ";
    string user;
    getline(cin,user);
    if(user.empty()){
        cout<<"Username empty\n";
        return;
    }

    while(true){
        string req="Available "+user+"\n";
        if(!sendN(sock,req.c_str(),req.size())){
            cout<<"Send failed\n";
            return;
        }
        string resp;
        if(!readLine(sock,resp)){
            cout<<"No response\n";
            return;
        }
        if(resp=="Available"){
            break;
        }
        cout<<"Server: "<<resp<<"\nUsername taken. Enter another username: ";
        getline(cin,user);
        if(user.empty()){
            return;
        }
    }

    cout<<"Enter password: ";
    string pass;
    getline(cin,pass);
    cout<<"Confirm password: ";
    string conf;
    getline(cin,conf);
    if(pass!=conf){
        cout<<"Passwords did not match\n";
        return;
    }

    string call="Create "+user+" "+pass+"\n";
    if(!sendN(sock,call.c_str(),call.size())){
        cout<<"Send failed\n";
        return;
    }

    string resp;
    if(!readLine(sock,resp)){
        cout<<"No response\n";
        return;
    }
    if(resp=="SUCCESS"){
        cout<<"Account created. Please login.\n";
    } else {
        cout<<"Account creation failed: "<<resp<<"\n";
    }
}

int main(){
    sock=socket(AF_INET,SOCK_STREAM,0);
    if(sock<0){
        perror("socket");
        return 1;
    }

    memset(&addr,0,sizeof(addr));
    addr.sin_family=AF_INET;
    addr.sin_port=htons(8080);
    inet_pton(AF_INET,"127.0.0.1",&addr.sin_addr);

    if(connect(sock,(struct sockaddr*)&addr,sizeof(addr))<0){
        perror("connect");
        close(sock);
        return 1;
    }

    cout<<"Connected to server.\n";
    while(true){
        cout<<"\n1. Login\n2. Signup\n3. Exit\nChoose: ";
        int opt;
        if(!(cin>>opt)){
            cin.clear();
            cin.ignore(numeric_limits<streamsize>::max(),'\n');
            continue;
        }
        if(opt==1){
            login();
        } else if(opt==2){
            signup();
        } else {
            break;
        }
    }

    cout<<"Service Ended\n";
    close(sock);
    return 0;
}