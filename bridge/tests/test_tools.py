import importlib.util
from pathlib import Path

spec = importlib.util.spec_from_file_location("make_account", Path(__file__).parents[1] / "tools" / "make_account.py")
make_account = importlib.util.module_from_spec(spec)
spec.loader.exec_module(make_account)


def test_cookie_header_to_netscape():
    raw = "accept: */*\ncookie: SID=abc; __Secure-3PAPISID=x/y=; HSID=q\nuser-agent: test\n"
    cookie = make_account.cookie_header(raw)
    out = make_account.netscape_cookies(cookie)
    rows = [line.split("\t") for line in out.splitlines() if line and not line.startswith("#")]
    assert [r[5] for r in rows] == ["SID", "__Secure-3PAPISID", "HSID"]
    assert rows[1][6] == "x/y="
    assert all(r[0] == ".youtube.com" and len(r) == 7 for r in rows)


def test_account_files_flat_or_nested(tmp_path):
    from ytm_bridge.config import Settings
    s = Settings(accounts_dir=tmp_path)
    assert s.browser_json("daniel") == tmp_path / "daniel.browser.json"
    (tmp_path / "jamie").mkdir()
    (tmp_path / "jamie" / "cookies.txt").write_text("x")
    assert s.cookies_source("jamie") == tmp_path / "jamie" / "cookies.txt"
