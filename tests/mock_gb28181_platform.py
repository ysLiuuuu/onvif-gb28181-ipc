#!/usr/bin/env python3
"""Mock platform: verifies digest registration, catalog, INVITE, PS/RTP and BYE."""
import socket, sys, time

PID="34020000002000000001"; DID="34020000001320000001"; CID="34020000001310000001"
def hs(m):
    r={}
    for x in m.split("\r\n")[1:]:
        if ":" in x:
            k,v=x.split(":",1); r[k.lower()]=v.strip()
    return r
def rsp(m,code,reason,extra=""):
    h=hs(m)
    return f"SIP/2.0 {code} {reason}\r\nVia: {h['via']}\r\nFrom: {h['from']}\r\nTo: {h['to']};tag=p\r\nCall-ID: {h['call-id']}\r\nCSeq: {h['cseq']}\r\n{extra}Content-Length: 0\r\n\r\n"
def req(method,uri,ip,cseq,body="",ctype=""):
    t=f"Content-Type: {ctype}\r\n" if ctype else ""
    return f"{method} {uri} SIP/2.0\r\nVia: SIP/2.0/UDP {ip}:5060;branch=z9hG4bK{cseq}\r\nFrom: <sip:{PID}@3402000000>;tag=p\r\nTo: <sip:{DID}@3402000000>\r\nCall-ID: test-{cseq}@{ip}\r\nCSeq: {cseq} {method}\r\n{t}Content-Length: {len(body.encode())}\r\n\r\n{body}"
def main():
    ip=sys.argv[1] if len(sys.argv)>1 else "192.168.137.25"
    sip=socket.socket(socket.AF_INET,socket.SOCK_DGRAM); sip.bind(("0.0.0.0",5060)); sip.settimeout(20)
    rtp=socket.socket(socket.AF_INET,socket.SOCK_DGRAM); rtp.bind(("0.0.0.0",30000)); rtp.settimeout(10)
    queried=invited=rtp_ok=catalog=False; end=time.time()+30
    while time.time()<end:
        raw,addr=sip.recvfrom(65535); m=raw.decode(errors="replace"); first=m.split("\r\n",1)[0]; cseq=hs(m).get("cseq","")
        print("RX",first,cseq,flush=True)
        if first.startswith("REGISTER"):
            if "authorization: digest" in m.lower(): sip.sendto(rsp(m,200,"OK").encode(),addr)
            else: sip.sendto(rsp(m,401,"Unauthorized",'WWW-Authenticate: Digest realm="3402000000", nonce="abcdef", algorithm=MD5\r\n').encode(),addr)
        elif first.startswith("MESSAGE") and "Keepalive" in m:
            sip.sendto(rsp(m,200,"OK").encode(),addr)
            if not queried:
                b=f'<?xml version="1.0"?><Query><CmdType>Catalog</CmdType><SN>1</SN><DeviceID>{DID}</DeviceID></Query>'
                sip.sendto(req("MESSAGE",f"sip:{DID}@{addr[0]}:{addr[1]}",ip,20,b,"Application/MANSCDP+xml").encode(),addr); queried=True
        elif first.startswith("MESSAGE") and "<Response>" in m and "Catalog" in m:
            sip.sendto(rsp(m,200,"OK").encode(),addr); catalog=CID in m
            if not invited:
                s=f"v=0\r\no={PID} 0 0 IN IP4 {ip}\r\ns=Play\r\nc=IN IP4 {ip}\r\nt=0 0\r\nm=video 30000 RTP/AVP 96\r\na=recvonly\r\na=rtpmap:96 PS/90000\r\ny=0100000001\r\n"
                sip.sendto(req("INVITE",f"sip:{CID}@{addr[0]}:{addr[1]}",ip,21,s,"application/sdp").encode(),addr); invited=True
        elif first.startswith("SIP/2.0 200") and "INVITE" in cseq and not rtp_ok:
            limit=time.time()+10
            while time.time()<limit:
                p,_=rtp.recvfrom(65535)
                if b"\x00\x00\x01\xba" in p[12:]: rtp_ok=True; break
            sip.sendto(req("BYE",f"sip:{CID}@{addr[0]}:{addr[1]}",ip,22).encode(),addr)
        elif first.startswith("SIP/2.0 200") and "BYE" in cseq:
            assert catalog and rtp_ok; print("PASS register+digest+keepalive+catalog+invite+PS/RTP+bye"); return 0
    raise RuntimeError("timeout")
if __name__=="__main__": raise SystemExit(main())
