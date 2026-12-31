#include <assert.h>
#include "../app/resman/include/session_model.h"
int main(void) {
    SESSION_SET s={.fgconsole=-1,.wantconsole=-1};
    assert(session_target(&s)==-1);
    session_set_host(&s,0,0,1);
    session_commit(&s,0);
    for (int i=-1;i<=8;i++) session_request(&s,i);
    assert(s.wantconsole==-1 && s.owner==1);
    for (int i=1;i<8;i++) {
        session_set_host(&s,i,1,i+10);
        session_request(&s,i);
        session_request(&s,i);
        assert(session_target(&s)==i);
    }
    session_request(&s,0);
    assert(s.wantconsole==-1);
    session_request(&s,7);
    session_set_host(&s,7,1,0);
    session_set_host(&s,7,1,17);
    assert(session_target(&s)==0);
    session_set_host(&s,0,1,2);
    session_commit(&s,session_target(&s));
    assert(s.owner==2 && s.fgconsole==0);
    session_request(&s,3);
    session_commit(&s,session_target(&s));
    assert(s.owner==13);
    session_set_host(&s,3,1,0);
    session_commit(&s,session_target(&s));
    assert(s.owner==2);
    session_set_host(&s,0,1,0);
    session_commit(&s,session_target(&s));
    assert(s.owner==1 && s.epoch==5);
    assert(!session_expired(0xffffffffu,1) && session_expired(1,1));
}
