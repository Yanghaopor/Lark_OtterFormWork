#!/bin/bash
export CHCP=65001
cat << 'INNER_EOF' > process_docs.py
import sys

def main():
    with open("D:/AllPorject/OtterCreat4.0/OtterFrameworkStandalone/OtterWidget.h", "rb") as f:
        content = f.read()
    
    # Try different encodings
    for encoding in ['gbk', 'gb2312', 'utf-8', 'utf-16']:
        try:
            decoded = content.decode(encoding)
            print(f"Successfully decoded with {encoding}")
            with open("temp_widget.txt", "w", encoding='utf-8') as out:
                out.write(decoded)
            return
        except Exception as e:
            pass
    print("Failed to decode")

if __name__ == "__main__":
    main()
INNER_EOF
python process_docs.py
