"""Exercise dedicated server, native game ABI, two UDP connects, restart and BSP47."""
import pathlib, socket, subprocess, time, tempfile
root=pathlib.Path(__file__).resolve().parents[1]
home=pathlib.Path(tempfile.mkdtemp(prefix='server-',dir=root/'build'))
log=home/'server-test/qconsole.log'
args=[str(root/'build/oe-server.exe'),'+set','fs_basepath',str(root/'build'),
      '+set','fs_homepath',str(home),'+set','fs_game','server-test',
      '+set','net_ip','127.0.0.1','+set','net_port','27970',
      '+set','logfile','2','+set','sv_pure','0','+set','vm_game','0',
      '+set','rconPassword','test-local-only','+map','renderer_fixture_46']
process=subprocess.Popen(args,creationflags=subprocess.CREATE_NO_WINDOW)
clients=[]
def request(sock,text):
    sock.sendto(b'\xff'*4+text.encode()+b'\n',('127.0.0.1',27970))
    while True:
        packet=sock.recv(65535)
        if packet.startswith(b'\xff'*4):return packet
def rcon(command):
    time.sleep(.6) # stock rcon rate limit is 500 ms
    with socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as sock:
        sock.settimeout(1)
        sock.sendto(b'\xff'*4+('rcon test-local-only '+command+'\n').encode(),('127.0.0.1',27970))
        reply=b''
        while True:
            try:reply+=sock.recv(65535)
            except socket.timeout:return reply
try:
    deadline=time.monotonic()+15
    while time.monotonic()<deadline:
        if process.poll() is not None:raise RuntimeError(f'server exited {process.returncode}; {log}')
        if log.exists() and 'GAME_RUN_FRAME' in log.read_text(errors='replace'):break
        time.sleep(.1)
    else:raise RuntimeError(f'server initialization timed out; {log}')
    for i in range(2):
        sock=socket.socket(socket.AF_INET,socket.SOCK_DGRAM);sock.settimeout(3);clients.append(sock)
        challenge=request(sock,'getchallenge 123').split()[1].decode()
        text='connect "'+f'\\protocol\\70\\qport\\{30000+i}\\challenge\\{challenge}\\name\\Probe{i}\\rate\\25000\\snaps\\20'+'"'
        packet=subprocess.check_output([str(root/'build/tests/server_connect_packet.exe'),text])
        sock.sendto(packet,('127.0.0.1',27970));reply=sock.recv(65535)
        assert b'connectResponse' in reply,reply
    status=request(clients[0],'getstatus test')
    assert b'Probe0' in status and b'Probe1' in status,status
    restarted=rcon('map_restart 0')
    assert b'GAME_INIT' in restarted,restarted
    changed=rcon('map renderer_fixture_47')
    assert b'Server: renderer_fixture_47' in changed,changed
    rcon('quit')
    process.wait(timeout=5)
    text=log.read_text(errors='replace')
    assert text.count('CLIENT_CONNECT')>=2,text[-4000:]
    assert process.returncode==0,process.returncode
    print('Server native game / two UDP connects / map_restart / BSP47 / clean shutdown: PASS')
    print('Log:',log)
finally:
    for sock in clients:sock.close()
    if process.poll() is None:process.kill();process.wait()
