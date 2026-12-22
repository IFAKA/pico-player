"""clip.py in.mp4 out.mp4 KB: the head of the video plus its densest run of pieces that fits"""
import sys,struct
d=open(sys.argv[1],'rb').read(); room=int(sys.argv[3])*1024; i=0; head=b''; frag=[]
while i+8<=len(d):
    s,t=struct.unpack('>I4s',d[i:i+8]); b=d[i:i+s]
    if t in(b'ftyp',b'moov'): head+=b
    elif t==b'moof': m=b
    elif t==b'mdat': frag.append(m+b)
    i+=s
best=max((f for f in frag if len(f)+len(head)<=room),key=len); k=frag.index(best); out=[best]
while k+1<len(frag) and len(head)+sum(map(len,out))+len(frag[k+1])<=room: k+=1; out.append(frag[k])
open(sys.argv[2],'wb').write(head+b''.join(out)); print(sys.argv[1],len(frag),'pieces, largest',max(map(len,frag)),'took',len(out),sum(map(len,out)))
