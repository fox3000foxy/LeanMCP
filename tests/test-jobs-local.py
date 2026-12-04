import json, os, subprocess, time, urllib.request
from urllib.error import HTTPError
port='18766'
env=os.environ.copy();env['MCP_TOKEN']='a'*64;env['MCP_ENABLE_SHELL']='1';env['MCP_ENABLE_JOBS']='1';env['HOME']=os.path.expanduser('~')
p=subprocess.Popen(['/tmp/leanmcp-jobs-test',port],cwd=os.getcwd(),env=env,stdout=subprocess.DEVNULL,stderr=subprocess.PIPE)
url=f'http://127.0.0.1:{port}/mcp?token='+env['MCP_TOKEN']
session=None
def call(method,params):
 global session
 data=json.dumps(dict(jsonrpc='2.0',id=1,method=method,params=params)).encode()
 headers={'Accept':'application/json, text/event-stream','Content-Type':'application/json'}
 if session:headers['Mcp-Session-Id']=session
 with urllib.request.urlopen(urllib.request.Request(url,data,headers),timeout=10) as r:
  if method=='initialize':session=r.headers['Mcp-Session-Id']
  raw=r.read().decode();return json.loads(raw.split('data: ',1)[1])['result']
try:
 time.sleep(.2)
 call('initialize',{'protocolVersion':'2025-11-25','capabilities':{},'clientInfo':{'name':'test','version':'1'}})
 names=[t['name'] for t in call('tools/list',{})['tools']]
 assert all(x in names for x in ('start_job','get_job','stop_job','list_jobs','job_logs'))
 def tool(name,**args):
  result=call('tools/call',{'name':name,'arguments':args})
  assert not result.get('isError'),result
  return result['structuredContent']
 # Reject malformed identifiers and nonexistent directories.
 bad=call('tools/call',{'name':'get_job','arguments':{'id':'../../etc/passwd'}})
 assert bad.get('isError'),bad
 bad=call('tools/call',{'name':'start_job','arguments':{'command':'true','cwd':'/definitely-not-a-real-leanmcp-directory'}})
 assert bad.get('isError'),bad
 j=tool('start_job',command='echo JOB_LOG_OK; sleep 2; exit 7',timeout=15,memory_mb=64)
 print('START',j)
 assert j['id'] in tool('list_jobs')
 # Restart the MCP server while the job remains managed by systemd.
 p.terminate();p.wait(timeout=5)
 p=subprocess.Popen(['/tmp/leanmcp-jobs-test',port],cwd=os.getcwd(),env=env,stdout=subprocess.DEVNULL,stderr=subprocess.PIPE)
 session=None
 time.sleep(.3)
 call('initialize',{'protocolVersion':'2025-11-25','capabilities':{},'clientInfo':{'name':'test','version':'1'}})
 time.sleep(3)
 s=tool('get_job',id=j['id']);print('STATUS',s)
 assert 'ExecMainStatus=7' in s['systemd'] and 'Result=exit-code' in s['systemd']
 logs=tool('job_logs',id=j['id'],lines=10);print('LOGS',logs)
 assert logs['id']==j['id'] and 'JOB_LOG_OK' in logs['output']
 # A child process must be terminated with its systemd cgroup.
 j2=tool('start_job',command='sleep 90',timeout=120,memory_mb=64)
 s=tool('stop_job',id=j2['id']);print('STOP',s)
 assert 'ActiveState=inactive' in s['systemd'] or 'ActiveState=failed' in s['systemd']
 # A noisy job must not grow its log beyond the per-process file limit.
 noisy=tool('start_job',command='yes NOISE',timeout=10,memory_mb=64)
 time.sleep(2)
 path=os.path.expanduser('~/.local/state/leanmcp/jobs/'+noisy['id']+'.log')
 size=os.path.getsize(path);print('NOISY_LOG_BYTES',size)
 assert size <= 1048576,size
 # Verify the stop operation kills grandchildren as well as the shell.
 import tempfile, pathlib, signal
 with tempfile.TemporaryDirectory(prefix='leanmcp-grandchild-') as td:
  marker=pathlib.Path(td)/'pid'
  nested=tool('start_job',command=f'sleep 90 & echo $! > {marker}; wait',timeout=120,memory_mb=64)
  for _ in range(30):
   if marker.exists():break
   time.sleep(.1)
  assert marker.exists(),'grandchild was not started'
  child_pid=int(marker.read_text())
  tool('stop_job',id=nested['id'])
  time.sleep(.3)
  proc=pathlib.Path(f'/proc/{child_pid}/stat')
  assert not proc.exists() or proc.read_text().split()[2]=='Z','grandchild still running'
  print('GRANDCHILD_STOPPED')
 # Reject systemd-disabled environments without silently launching an attached child.
 env2=env.copy();env2['MCP_JOBS_DISABLE_SYSTEMD']='1'
 p.terminate();p.wait(timeout=5)
 p=subprocess.Popen(['/tmp/leanmcp-jobs-test',port],cwd=os.getcwd(),env=env2,stdout=subprocess.DEVNULL,stderr=subprocess.PIPE)
 session=None;time.sleep(.3)
 call('initialize',{'protocolVersion':'2025-11-25','capabilities':{},'clientInfo':{'name':'test','version':'1'}})
 bad=call('tools/call',{'name':'start_job','arguments':{'command':'true'}})
 assert bad.get('isError') and 'unsupported' in bad['content'][0]['text'],bad
 print('NO_SYSTEMD_REJECTED')
 print('PASS')
finally:
 p.terminate();p.wait(timeout=5)
