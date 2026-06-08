from pathlib import Path
import sys

EDITORIAL_ROOT = Path("docs/articles-editorial")

def find_file(cat_id, ci, topic_id):
    folder = EDITORIAL_ROOT / f"{ci:02d}-{cat_id}"
    if not folder.exists():
        return None
        
    # 1. ending with topic_id.md
    for f in folder.glob("*.md"):
        if f.name.endswith(f"{topic_id}.md"):
            return f
            
    # 2. contains topic_id
    for f in folder.glob("*.md"):
        if topic_id in f.name:
            return f
            
    # 3. fallback to first md file
    md_files = list(folder.glob("*.md"))
    if md_files:
        return md_files[0]
        
    return None

sys.path.append('docs')
from build_lark_docs import CATEGORIES
for ci, c in enumerate(CATEGORIES, start=1):
    for t in c['topics']:
        topic_id = t[0]
        f = find_file(c['id'], ci, topic_id)
        if f:
            print(f"Matched {c['id']}/{topic_id} -> {f}")
