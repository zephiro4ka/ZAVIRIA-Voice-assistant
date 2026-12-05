import subprocess, os, sys
E = r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe"
here = os.path.dirname(os.path.abspath(__file__))
for job in sys.argv[1:]:
    parts = job.split(':')
    name, t = parts[0], parts[1]
    light = parts[2] if len(parts) > 2 else '0'
    out = os.path.join(here, '%s_%s%s.png' % (name, t, 'L' if light == '1' else ''))
    url = 'file:///' + os.path.join(here, name + '.html').replace(os.sep, '/') + '?t=%s&light=%s' % (t, light)
    subprocess.run([E, '--headless=new', '--use-angle=swiftshader', '--enable-unsafe-swiftshader', '--ignore-gpu-blocklist', '--hide-scrollbars',
                    '--virtual-time-budget=60000', '--window-size=960,540', '--screenshot=' + out, url], capture_output=True)
    print(os.path.basename(out), os.path.exists(out))
