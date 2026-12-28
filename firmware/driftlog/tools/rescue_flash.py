"""Runs by itself before every "-e ota" upload (extra_scripts in platformio.ini), v3.35.1.

The upload is most reliable in rescue mode, where the module does nothing but wait for new
firmware. You used to get there by holding the encoder at power-on; now this script asks the
module over WiFi to restart into it, waits until it is there, and then the upload starts.

If anything here fails (older firmware, module not reachable) the upload is simply tried anyway.
"""
import time
import urllib.request

# No proxy: the module is on the local network
OPENER = urllib.request.build_opener(urllib.request.ProxyHandler({}))


def ask(ip, post, timeout):
    """The module's answer: "rescue" = it is there, "restarting" = on its way, "" = no useful answer"""
    try:
        request = urllib.request.Request("http://%s/api/rescue" % ip, data=b"" if post else None)
        with OPENER.open(request, timeout=timeout) as answer:
            return answer.read(40).decode("ascii", "ignore").strip()
    except Exception:  # not reachable, or a firmware without this address (404)
        return ""


def to_rescue(ip, wait_s=40):
    answer = ask(ip, True, 8)
    if answer == "rescue":
        print("Module is in rescue mode already")
        return True
    if answer != "restarting":
        print("Module can't restart into rescue mode by itself: trying the upload as it is.")
        print("If that fails: hold the encoder while you switch the module on, then upload again.")
        return False
    print("Module restarts into rescue mode ...")
    end = time.time() + wait_s
    while time.time() < end:
        time.sleep(1)
        if ask(ip, False, 2) == "rescue":
            print("Module is ready for the upload")
            return True
    print("No answer from rescue mode: trying the upload anyway")
    return False


def before_upload(source, target, env):
    to_rescue(env.subst("$UPLOAD_PORT"))


if __name__ != "__main__":
    try:
        Import("env")  # noqa: F821  (PlatformIO gives us this)
        env.AddPreAction("upload", before_upload)  # noqa: F821
    except NameError:
        pass  # imported by a test on the PC
