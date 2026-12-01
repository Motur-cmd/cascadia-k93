import sys,re
def parse(txt):
    out=[]
    for b in txt.split("== t=")[1:]:
        t=b.split("\n")[0]
        h=" ".join(l.split(":",1)[1] for l in b.split("\n") if re.match(r"\s+[0-9a-f]{2}:",l))
        v=[int(x,16) for x in h.split()]
        out.append((t,{i//2+1:v[i] for i in range(0,len(v),2)}))
    return out
idle=parse(open(sys.argv[1]).read())[0][1]
caps=parse(open(sys.argv[2]).read())
diff=[r for r in sorted(idle) if any(c.get(r)!=idle[r] for _,c in caps)]
print(len(caps),"captures; changed regs:",len(diff))
print("reg idle | "+" ".join("%3s"%t for t,_ in caps))
for r in diff:
    print("%02x  %02x  | "%(r,idle[r])+" ".join(" %02x"%c.get(r,-1) for _,c in caps))
