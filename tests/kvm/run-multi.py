"""run-multi.py - boot multi.iso + ov.qcow2 (current directory) multi-user with
an emulated Arc; at "TYPE-NOW" on the console press keys on the emulated USB
keyboard. Ends when the guest powers off. Serial log: multi.log. The card's
memory is /dev/shm/bar-multi. BOOTDISK=1: boot from the disk, not multi.iso."""
import subprocess,os,re,select,socket,time
bar="/dev/shm/bar-multi"
open(bar,"wb").truncate(16<<30)
p=subprocess.Popen(["qemu-system-x86_64","-enable-kvm","-machine","pc","-cpu","host","-smp","4","-m","3G","-display","none","-no-reboot","-nic","none","-serial","stdio","-monitor","unix:mon.sock,server=on,wait=off",*(["-boot","c"] if os.environ.get("BOOTDISK") else ["-cdrom","multi.iso","-boot","d"]),"-drive","file=ov.qcow2,format=qcow2,if=none,id=l","-device","nvme,serial=LEX,drive=l","-object",f"memory-backend-file,id=vram,mem-path={bar},size=16G,share=on","-device","ivshmem-plain,memdev=vram","-device","qemu-xhci","-device","usb-kbd"],stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
buf=b"";log=open("multi.log","wb");t0=time.time();done=False;typed=False
pats=[(rb"root device[^\n]*:",b"wedge:netbsd-root"),(rb"dump device[^\n]*:",b""),(rb"file system \(default[^\n]*:",b""),(rb"init path[^\n]*:",b"")]
try:
    while time.time()-t0<int(os.environ.get("MT","110")):
        r,_,_=select.select([p.stdout],[],[],1)
        if not r: continue
        d=os.read(p.stdout.fileno(),65536)
        if not d: done=True;break
        log.write(d);log.flush();buf+=d
        if pats and re.search(pats[0][0],buf):
            p.stdin.write(pats[0][1]+b"\r");p.stdin.flush();buf=b"";pats.pop(0)
        if not typed and b"TYPE-NOW" in buf:
            typed=True;time.sleep(1.5);s=socket.socket(socket.AF_UNIX);s.connect("mon.sock")
            for k in "abcdef": s.sendall(b"sendkey "+k.encode()+b"\n");time.sleep(.2)
            s.close()
finally:
    p.kill() if not done else None
    p.wait();os.unlink(bar)
print("guest powered off" if done else "NO POWER-OFF within limit",round(time.time()-t0),"s")
