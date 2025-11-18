#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <cstring>
#include <pthread.h>
#include <mysql.h>
#include <iostream>
#include <sstream>
#include <fstream>
#include <vector>
#include <sys/stat.h>
#include <sys/types.h>
#include <ctime>

using namespace std;
// mentioning the Port number that we are using
#define PORT 8080

// These are the credentials for connecting to the local-DataBase
const char* DB_HOST = "127.0.0.1";
const char* DB_USER = "root";
const char* DB_PASS = "BhavikGarg@30";
const char* DB_NAME = "file_sharing";


// this fxn basically 
static bool recvN(int s,char* b,long long n) {
    long long got=0;
    while(got<n) {
        ssize_t r=recv(s,b+got,(size_t)(n-got),0);
        if(r<=0) {
            return false;
        }
        got+=r;
    }
    return true;
}

static bool sendN(int s,const char* b,long long n) {
    long long sent=0;
    while(sent<n) {
        ssize_t r=send(s,b+sent,(size_t)(n-sent),0);
        if(r<=0) {
            return false;
        }
        sent+=r;
    }
    return true;
}

static bool recvLine(int s,string& out) {
    out.clear();
    char ch;
    while(true) {
        ssize_t r=recv(s,&ch,1,0);
        if(r<=0) {
            return false;
        }
        if(ch=='\n') {
            break;
        }
        out.push_back(ch);
        if(out.size()>16384) {
            break;
        }
    }
    return true;
}

struct S {
    int sock;
    MYSQL* conn;
    int id=-1;
};

static bool user_exists(MYSQL* conn,const string& name) {
    string q="SELECT user_id FROM users WHERE user_name='"+name+"'";
    if(mysql_query(conn,q.c_str())) {
        return false;
    }
    MYSQL_RES* res=mysql_store_result(conn);
    if(!res) {
        return false;
    }
    bool ok=mysql_num_rows(res)>0;
    mysql_free_result(res);
    return ok;
}

static bool create_user(MYSQL* conn,const string& name,const string& pw) {
    string q="INSERT INTO users(user_name, pswd) VALUES('"+name+"','"+pw+"')";
    return mysql_query(conn,q.c_str())==0;
}

static int login(MYSQL* conn,const string& name,const string& pw) {
    string q="SELECT user_id FROM users WHERE user_name='"+name+"' AND pswd='"+pw+"'";
    if(mysql_query(conn,q.c_str())) {
        return -1;
    }
    MYSQL_RES* res=mysql_store_result(conn);
    if(!res) {
        return -1;
    }
    if(mysql_num_rows(res)==0) {
        mysql_free_result(res);
        return -1;
    }
    MYSQL_ROW row=mysql_fetch_row(res);
    int uid=atoi(row[0]);
    mysql_free_result(res);
    return uid;
}

static void upload(S* s,const string& hdr) {
    if(s->id==-1) {
        sendN(s->sock,"FAIL\n",5);
        return;
    }

    istringstream is(hdr);
    string cmd,priv,typ,kw,szs;
    is>>cmd>>priv>>typ>>kw>>szs;
    if(cmd!="UPLOAD") {
        sendN(s->sock,"FAIL\n",5);
        return;
    }

    long long sz=atoll(szs.c_str());
    if(sz<=0) {
        sendN(s->sock,"FAIL\n",5);
        return;
    }

    vector<char> buf((size_t)sz);
    if(!recvN(s->sock,buf.data(),sz)) {
        return;
    }

    struct stat st={0};
    if(stat("uploads",&st)==-1) {
        mkdir("uploads",0777);
    }

    time_t t=time(nullptr);
    string p="uploads/"+to_string(s->id)+"_"+to_string(t);

    ofstream ofs(p,ios::binary);
    if(!ofs.is_open()) {
        sendN(s->sock,"FAIL\n",5);
        return;
    }
    ofs.write(buf.data(),sz);
    ofs.close();

    string q="INSERT INTO Documents(owner_id, is_private, type_of_file, key_word, file_path) VALUES("+
             to_string(s->id)+","+priv+",'"+typ+"','"+kw+"','"+p+"')";
    if(mysql_query(s->conn,q.c_str())) {
        sendN(s->sock,"FAIL\n",5);
        return;
    }

    sendN(s->sock,"SUCCESS\n",8);
}

static void download(S* s,int fid) {
    string q="SELECT owner_id, is_private, file_path FROM Documents WHERE file_id="+to_string(fid);
    if(mysql_query(s->conn,q.c_str())) {
        sendN(s->sock,"FAIL\n",5);
        return;
    }

    MYSQL_RES* res=mysql_store_result(s->conn);
    if(!res || mysql_num_rows(res)==0) {
        if(res) {
            mysql_free_result(res);
        }
        sendN(s->sock,"FAIL\n",5);
        return;
    }

    MYSQL_ROW row=mysql_fetch_row(res);
    int owner=atoi(row[0]);
    int priv=atoi(row[1]);
    string path=row[2]?row[2]:"";
    mysql_free_result(res);

    if(priv==1 && owner!=s->id) {
        sendN(s->sock,"DENIED\n",7);
        return;
    }

    ifstream ifs(path,ios::binary|ios::ate);
    if(!ifs.is_open()) {
        sendN(s->sock,"FAIL\n",5);
        return;
    }

    long long sz=ifs.tellg();
    ifs.seekg(0);

    string head="FILESIZE "+to_string(sz)+"\n";
    if(!sendN(s->sock,head.c_str(),head.size())) {
        ifs.close();
        return;
    }

    vector<char> buf((size_t)sz);
    ifs.read(buf.data(),sz);
    ifs.close();

    if(!sendN(s->sock,buf.data(),sz)) {
        return;
    }
}

static void history(S* s) {
    if(s->id==-1) {
        sendN(s->sock,"FAIL\n",5);
        return;
    }

    string q="SELECT file_id, type_of_file, key_word, file_path, date_of_upload FROM Documents WHERE owner_id="+to_string(s->id);
    if(mysql_query(s->conn,q.c_str())) {
        sendN(s->sock,"FAIL\n",5);
        return;
    }

    MYSQL_RES* res=mysql_store_result(s->conn);
    if(!res) {
        // send "No uploads found." and END marker
        sendN(s->sock,"No uploads found.\n",18);
        sendN(s->sock,"END\n",4);
        return;
    }

    string out;
    MYSQL_ROW row;
    while((row=mysql_fetch_row(res))) {
        out+="ID: "+string(row[0]?row[0]:"0");
        out+=" | Type: "+string(row[1]?row[1]:"unknown");
        out+=" | Keyword: "+string(row[2]?row[2]:"");
        out+=" | Path: "+string(row[3]?row[3]:"");
        out+=" | Date: "+string(row[4]?row[4]:"")+"\n";
    }
    mysql_free_result(res);

    if(out.empty()) {
        out="No uploads found.\n";
    }
    // send full output and an END marker so client knows when to stop reading
    if(!sendN(s->sock,out.c_str(),out.size())) {
        return;
    }
    if(out.back()!='\n') {
        sendN(s->sock,"\n",1);
    }
    sendN(s->sock,"END\n",4);
}

static void search(S* s,const string& kw) {
    string q="SELECT file_id, owner_id, is_private, type_of_file, key_word FROM Documents WHERE key_word LIKE '%"+kw+"%'";
    if(mysql_query(s->conn,q.c_str())) {
        sendN(s->sock,"FAIL\n",5);
        return;
    }

    MYSQL_RES* res=mysql_store_result(s->conn);
    if(!res) {
        sendN(s->sock,"No results found.\n",18);
        sendN(s->sock,"END\n",4);
        return;
    }

    string out;
    MYSQL_ROW row;
    while((row=mysql_fetch_row(res))) {
        int priv=atoi(row[2]?row[2]:"0");
        int owner=atoi(row[1]?row[1]:"0");
        if(priv==1 && owner!=s->id) {
            continue;
        }
        out+="ID: "+string(row[0]?row[0]:"0");
        out+=" | Type: "+string(row[3]?row[3]:"unknown");
        out+=" | Keyword: "+string(row[4]?row[4]:"")+"\n";
    }
    mysql_free_result(res);

    if(out.empty()) {
        out="No results found.\n";
    }
    if(!sendN(s->sock,out.c_str(),out.size())) {
        return;
    }
    if(out.back()!='\n') {
        sendN(s->sock,"\n",1);
    }
    sendN(s->sock,"END\n",4);
}

static void* worker_thread(void* arg) {
    S* s=(S*)arg;
    while(true) {
        string ln;
        if(!recvLine(s->sock,ln)) {
            break;
        }
        if(ln.empty()) {
            continue;
        }

        istringstream is(ln);
        string cmd;
        is>>cmd;

        if(cmd=="Available") {
            string u;
            is>>u;
            if(u.empty()) {
                sendN(s->sock,"FAIL\n",5);
            } else {
                user_exists(s->conn,u) ? sendN(s->sock,"Taken\n",6) : sendN(s->sock,"Available\n",10);
            }

        } else if(cmd=="Create") {
            string u,p;
            is>>u>>p;
            if(u.empty() || p.empty()) {
                sendN(s->sock,"FAIL\n",5);
            } else {
                create_user(s->conn,u,p) ? sendN(s->sock,"SUCCESS\n",8) : sendN(s->sock,"FAIL\n",5);
            }

        } else if(cmd=="Login_verify") {
            string u,p;
            is>>u>>p;
            int id=login(s->conn,u,p);
            if(id==-1) {
                sendN(s->sock,"FAIL\n",5);
            } else {
                s->id=id;
                sendN(s->sock,"SUCCESS\n",8);
            }

        } else if(cmd=="HISTORY" || cmd=="History" || cmd=="history") {
            history(s);

        } else if(cmd=="SEARCH" || cmd=="Search" || cmd=="search") {
            string kw;
            is>>kw;
            search(s,kw);

        } else if(cmd=="UPLOAD") {
            upload(s,ln);

        } else if(cmd=="DOWNLOAD") {
            int fid;
            is>>fid;
            download(s,fid);

        } else {
            sendN(s->sock,"UNKNOWN\n",8);
        }
    }

    close(s->sock);
    if(s->conn) {
        mysql_close(s->conn);
    }
    delete s;
    return NULL;
}

int main() {
    int lfd=socket(AF_INET,SOCK_STREAM,0);
    if(lfd<0) {
        perror("socket");
        return 1;
    }

    int opt=1;
    setsockopt(lfd,SOL_SOCKET,SO_REUSEADDR,&opt,sizeof(opt));

    sockaddr_in a;
    memset(&a,0,sizeof(a));
    a.sin_family=AF_INET;
    a.sin_addr.s_addr=INADDR_ANY;
    a.sin_port=htons(PORT);

    if(::bind(lfd,(sockaddr*)&a,sizeof(a))<0) {
        perror("bind");
        return 1;
    }
    if(listen(lfd,10)<0) {
        perror("listen");
        return 1;
    }

    cout<<"SERVER RUNNING on port "<<PORT<<endl;

    while(true) {
        int cfd=accept(lfd,NULL,NULL);
        if(cfd<0) {
            continue;
        }

        S* s=new S();
        s->sock=cfd;

        MYSQL* conn=mysql_init(NULL);
        if(!mysql_real_connect(conn,DB_HOST,DB_USER,DB_PASS,DB_NAME,3306,NULL,0)) {
            cerr<<"MySQL connect error: "<<mysql_error(conn)<<endl;
        }
        s->conn=conn;

        pthread_t t;
        pthread_create(&t,NULL,worker_thread,s);
        pthread_detach(t);
    }

    close(lfd);
    return 0;
}