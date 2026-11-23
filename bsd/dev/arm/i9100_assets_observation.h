/* Bounded assetsd startup observations. No syscall/permission/process changes. */
#ifndef I9100_ASSETS_OBSERVATION_H
#define I9100_ASSETS_OBSERVATION_H
#define I9100_ASSETS_WORDS 48U
volatile uint32_t i9100_assets_diag[4+64*I9100_ASSETS_WORDS]={1,64,I9100_ASSETS_WORDS,0};
volatile uint32_t i9100_assets_first_failure[I9100_ASSETS_WORDS];
static volatile UInt32 i9100_assets_guard;
static int i9100_assets_name_match(const char *name)
{ return name && !strcmp(name,"assetsd"); }
static int i9100_assets_path_match(const char *path)
{ return path && !strcmp(path,"/System/Library/Frameworks/AssetsLibrary.framework/Support/assetsd"); }
static void i9100_assets_publish(unsigned pid,unsigned idversion,unsigned task,
    unsigned thread,unsigned code,unsigned stage,unsigned error,unsigned result,
    unsigned pc,unsigned lr,unsigned extra,unsigned child,unsigned copy_error,
    unsigned argument_error,const char *name,const char *policy,const char *path,
    unsigned first_failure)
{
    if(!pid || !idversion || !task || !thread || !name ||
       !OSCompareAndSwap(0U,1U,&i9100_assets_guard))return;
    unsigned sequence=i9100_assets_diag[3];
    if(sequence==UINT32_MAX)goto done;
    sequence++;
    volatile uint32_t *r=&i9100_assets_diag[4+((sequence-1U)&63U)*I9100_ASSETS_WORDS];
    memset((void *)r,0,I9100_ASSETS_WORDS*4);
    r[1]=pid;r[2]=idversion;r[3]=task;r[4]=thread;r[5]=code;r[6]=stage;
    r[7]=error;r[8]=result;r[9]=pc;r[10]=lr;r[11]=extra;r[12]=child;
    r[13]=copy_error;r[14]=argument_error;r[15]=1;
    strncpy((char *)&r[16],name,15);
    if(policy)strncpy((char *)&r[20],policy,31);
    if(path)strncpy((char *)&r[28],path,79);
    OSMemoryBarrier();r[0]=sequence;i9100_assets_diag[3]=sequence;
    if(first_failure && !i9100_assets_first_failure[0]){
        memcpy((void *)&i9100_assets_first_failure[1],(const void *)&r[1],(I9100_ASSETS_WORDS-1)*4);
        OSMemoryBarrier();i9100_assets_first_failure[0]=sequence;
    }
done:
    OSMemoryBarrier();i9100_assets_guard=0;
}
static void i9100_assets_note(proc_t p,unsigned code,void *arguments,
    unsigned argument_error,unsigned stage,int error,unsigned result,
    const arm_saved_state_t *state)
{
    if(!p || !state || ml_at_interrupt_context() || !ml_get_interrupts_enabled() ||
       get_preemption_level()!=0)return;
    int enabled=0;
    if(!PE_parse_boot_argn("i9100xpcdiag",&enabled,sizeof(enabled)) || enabled!=1)return;
    unsigned actor=i9100_assets_name_match(p->p_comm),selected=0,extra=0,child=0,copy_error=0;
    char path[80]={0},policy[32]={0};size_t copied=0;user_addr_t target=0;
    /* SETEXEC posix_spawn can replace this context in-place. Its old user
     * arguments are no longer valid after the new assetsd image is installed. */
    unsigned replaced=actor && stage==2 && !error &&
        (code==SYS_execve || code==SYS_posix_spawn);
    if(!argument_error && !replaced && code==SYS_execve)target=((const struct execve_args *)arguments)->fname;
    if(!argument_error && !replaced && code==SYS_posix_spawn)target=((const struct posix_spawn_args *)arguments)->path;
    if(replaced)extra=1;
    if(target){
        copy_error=copyinstr(target,path,sizeof(path),&copied);path[79]=0;
        selected=!copy_error && i9100_assets_path_match(path);
        if(!actor && !selected)return;
        if(stage==2 && !error && code==SYS_posix_spawn){
            user_addr_t ptr=((const struct posix_spawn_args *)arguments)->pid;
            if(ptr)copy_error=copyin(ptr,&child,sizeof(child));
        }
    }else if(!actor)return;
    unsigned critical=code==SYS___mac_syscall || code==SYS_exit ||
        code==SYS_execve || code==SYS_posix_spawn;
    if(!argument_error && actor && stage==2){
        user_addr_t file=0;
        switch(code){
        case SYS_open:case SYS_open_nocancel:{
            const struct open_args *a=arguments;file=a->path;extra=a->flags;critical=1;break;
        }
        case SYS_stat64:file=((const struct stat64_args *)arguments)->path;break;
        case SYS_lstat64:file=((const struct lstat64_args *)arguments)->path;break;
        case SYS_access:file=((const struct access_args *)arguments)->path;break;
        case SYS_mkdir:file=((const struct mkdir_args *)arguments)->path;critical=1;break;
        case SYS_flock:{const struct flock_args *a=arguments;extra=a->fd;child=a->how;critical=1;break;}
        case SYS_fcntl:case SYS_fcntl_nocancel:{const struct fcntl_args *a=arguments;extra=a->fd;child=a->cmd;critical=1;break;}
        }
        if(file){copy_error=copyinstr(file,path,sizeof(path),&copied);path[79]=0;}
    }
    if(!argument_error && actor && code==SYS___mac_syscall){
        const struct __mac_syscall_args *a=arguments;extra=a->call;
        copy_error=copyinstr(a->policy,policy,sizeof(policy),&copied);policy[31]=0;
    }else if(!argument_error && actor && code==SYS_exit){
        extra=((const struct exit_args *)arguments)->rval;
    }else if(!argument_error && actor && stage==2 &&
        (code==SYS_write || code==SYS_write_nocancel)){
        const struct write_args *a=arguments;
        if(a->fd==2 && a->nbyte){
            unsigned n=a->nbyte<79?(unsigned)a->nbyte:79;
            copy_error=copyin(a->cbuf,path,n);path[n]=0;critical=1;extra=n;
        }
    }
    if(!critical && (stage!=2 || !error))return;
    i9100_assets_publish(p->p_pid,p->p_idversion,(unsigned)(uintptr_t)p->task,
        (unsigned)(uintptr_t)current_thread(),code,stage,error,result,state->pc,state->lr,
        extra,child,copy_error,argument_error,p->p_comm,policy,path,
        stage==2 && error && (selected || (code==SYS___mac_syscall && extra==1)));
}
#endif
