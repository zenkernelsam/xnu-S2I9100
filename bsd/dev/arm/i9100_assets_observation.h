/* Bounded assetsd startup observations. No syscall/permission/process changes. */
#ifndef I9100_ASSETS_OBSERVATION_H
#define I9100_ASSETS_OBSERVATION_H
#define I9100_ASSETS_WORDS 48U
volatile uint32_t i9100_assets_diag[4+64*I9100_ASSETS_WORDS]={1,64,I9100_ASSETS_WORDS,0};
volatile uint32_t i9100_assets_first_failure[I9100_ASSETS_WORDS];
static volatile UInt32 i9100_assets_guard;
/* Original iOS6 sandbox_check operation2 uses six 64-bit fields, including
 * zero-extended pointers on ARM32. Keep these observations separate from
 * the startup/file ring so a respawn cannot overwrite the first failed
 * file-write query. No permission or query-result changes. */
#define I9100_ASSETS_QUERY_WORDS 80U
volatile uint32_t i9100_assets_query_diag[4+16*I9100_ASSETS_QUERY_WORDS]={1,16,I9100_ASSETS_QUERY_WORDS,0};
volatile uint32_t i9100_assets_query_first_failure[I9100_ASSETS_QUERY_WORDS];
static volatile UInt32 i9100_assets_query_guard;
static void i9100_assets_query_note(proc_t p,const struct __mac_syscall_args *a,
    unsigned stage,int error,unsigned result,const arm_saved_state_t *state)
{
    if(stage!=2 || a->call!=2)return;
    uint32_t row[I9100_ASSETS_QUERY_WORDS]={0},query[12]={0};
    size_t copied=0;
    row[1]=p->p_pid;row[2]=p->p_idversion;row[3]=(unsigned)(uintptr_t)p->task;
    row[4]=(unsigned)(uintptr_t)current_thread();row[5]=stage;row[6]=error;
    row[7]=result;row[8]=state->pc;row[9]=state->lr;row[10]=1;
    row[11]=copyin(a->arg,query,sizeof(query));
    if(!row[11]){
        memcpy(&row[16],query,sizeof(query));row[15]|=1U;
        /* Never truncate an ABI pointer's high word into another address.
         * filter1 is the original pathname filter; other forms stay raw. */
        if(query[4] && !query[5]){
            row[12]=copyinstr((user_addr_t)query[4],&row[28],64,&copied);
            row[78]=(unsigned)copied;
            ((char *)&row[28])[63]=0;
            if(!row[12])row[15]|=2U;
        }
        if(query[6]==1U && !query[7] && query[8] && !query[9]){
            copied=0;
            row[13]=copyinstr((user_addr_t)query[8],&row[44],128,&copied);
            row[79]=(unsigned)copied;
            ((char *)&row[44])[127]=0;
            if(!row[13])row[15]|=4U;
        }
        /* Failure leaves the user decision slot undefined. Never read it
         * to manufacture an allowed/denied result for ENOPOLICY. */
        if(!error && query[0] && !query[1]){
            row[14]=copyin((user_addr_t)query[0],&row[76],8);
            if(!row[14])row[15]|=8U;
        }
    }
    if(!p->p_pid || !p->p_idversion || !p->task ||
       !OSCompareAndSwap(0U,1U,&i9100_assets_query_guard))return;
    unsigned sequence=i9100_assets_query_diag[3];
    if(sequence==UINT32_MAX)goto done;
    row[0]=++sequence;
    volatile uint32_t *slot=&i9100_assets_query_diag[4+((sequence-1U)&15U)*I9100_ASSETS_QUERY_WORDS];
    slot[0]=0;
    memcpy((void *)&slot[1],&row[1],(I9100_ASSETS_QUERY_WORDS-1U)*4);
    OSMemoryBarrier();slot[0]=sequence;i9100_assets_query_diag[3]=sequence;
    if(error && (row[15]&6U)==6U &&
       !strcmp((const char *)&row[28],"file-write-data") &&
       !i9100_assets_query_first_failure[0]){
        memcpy((void *)&i9100_assets_query_first_failure[1],&row[1],(I9100_ASSETS_QUERY_WORDS-1U)*4);
        OSMemoryBarrier();i9100_assets_query_first_failure[0]=sequence;
    }
done:
    OSMemoryBarrier();i9100_assets_query_guard=0;
}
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
#if BOARD_CONFIG_EXYNOS4210_I9100
    extern int i9100_bootargs_xpcdiag_enabled(void);
    if(__builtin_expect(!i9100_bootargs_xpcdiag_enabled(), 1))return;
#else
    int enabled=0;
    if(!PE_parse_boot_argn("i9100xpcdiag",&enabled,sizeof(enabled)) || enabled!=1)return;
#endif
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
        if(!copy_error && !strcmp(policy,"Sandbox"))
            i9100_assets_query_note(p,a,stage,error,result,state);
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
