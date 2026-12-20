"""Builds snake.html: one self-contained file (page + simulation + built-in agent).
   python build_web.py [agent.snk]      default agent: ../agents/demo_agent.snk"""
import base64, os, sys
here = os.path.dirname(os.path.abspath(__file__))
snk = sys.argv[1] if len(sys.argv) > 1 else os.path.join(here, "..", "agents", "demo_agent.snk")
html = open(os.path.join(here, "template.html"), encoding="utf-8").read()
html = html.replace("/*CORE_JS*/", open(os.path.join(here, "snake_core.js"), encoding="utf-8").read())
html = html.replace("__AGENT_B64__", base64.b64encode(open(snk, "rb").read()).decode())
out = os.path.join(here, "snake.html")
open(out, "w", encoding="utf-8").write(html)
print(f"wrote {out} ({len(html) / 1024:.0f} KB) with agent {os.path.basename(snk)}")
