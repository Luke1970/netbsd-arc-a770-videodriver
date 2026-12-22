import subprocess,sys,time,os,select,re
BOOT=os.environ["BOOT"]; cmds=open(sys.argv[1]).read().splitlines()
p=subprocess.Popen(["qemu-system-x86_64","-enable-kvm","-machine","pc","-cpu","host","-smp",os.environ.get("SMP","4"),"-m",os.environ.get("MEM","2G"),"-display","none","-no-reboot","-nic","none","-monitor","none","-serial","stdio",
"-cdrom",BOOT,"-boot","d",
"-drive","file=ov.qcow2,format=qcow2,if=none,id=l","-device","nvme,serial=LEX,drive=l",
"-drive","file=fat.img,format=raw,if=none,id=f","-device","nvme,serial=FAT,drive=f"] + os.environ.get("QEMU_EXTRA","").split(),stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
buf=b"";log=open("serial.log","wb")
def wait(pat,t):
    global buf
    end=time.time()+t
    while time.time()<end:
        m=re.search(pat,buf)
        if m: buf=buf[m.end():]; return m.group(0)
        r,_,_=select.select([p.stdout],[],[],1)
        if r:
            d=os.read(p.stdout.fileno(),65536)
            if not d: return None
            log.write(d);log.flush();buf+=d
    return None
def send(s): p.stdin.write(s.encode()+b"\r"); p.stdin.flush()
DB=rb"db\{\d+\}>|--db_more--|Stopped in"
try:
    for i in range(8):
        r=wait(rb"(pathname of shell[^\n]*:|root device[^\n]*:|dump device[^\n]*:|file system \(default[^\n]*:|init path[^\n]*:|"+DB+rb")",25); print("GOT",r)
        if r is None: break
        if b"root device" in r: send(sys.argv[2])
        elif b"pathname" in r: break
        elif b"db{" in r: send("bt"); wait(rb"zzz",5); break
        else: send("")
    if r and b"pathname" in r:
        send("/bin/sh"); wait(rb"# ",20)
        for c in cmds:
            send(c+"; echo RC=$?_"); x=wait(rb"(RC=\d+_|"+DB+rb")",int(os.environ.get("CMDT","100"))); print(c,"=>",x)
            if x is None or not x.startswith(b"RC"):
                print("KERNEL CRASHED OR HUNG"); wait(rb"zzz",2); break
            wait(rb"# ",10)
    # SIGKILL loses qcow2 metadata QEMU still caches. When the overlay is kept,
    # set POWEROFF=1 for a clean guest shutdown and a normal QEMU exit.
    if os.environ.get("POWEROFF"):
        send("halt -p"); wait(rb"zzz",30)
        try: print("clean exit", p.wait(timeout=10))
        except subprocess.TimeoutExpired: print("NO CLEAN EXIT")
finally:
    p.kill(); p.wait(); log.close()
