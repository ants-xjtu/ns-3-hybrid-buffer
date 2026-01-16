import csv
import argparse
import os
import sys

def main():
    # 1. 配置命令行参数
    parser = argparse.ArgumentParser(description="根据指定列拆分 NS-3 统计 CSV 文件")
    parser.add_argument("-t", "--testname", required=True, help="测试案例名称 (testname)")
    parser.add_argument("-s", "--statsname", required=True, help="统计项名称 (statsname)")
    parser.add_argument("-k", "--keys", required=True, nargs='+', help="用于拆分的列名，例如: port priority")
    parser.add_argument("-d", "--dir", default=".", help="文件所在目录 (默认为当前目录)")

    args = parser.parse_args()

    # 2. 构建输入文件名
    # 格式示例: voq-stats-star-sim-test.csv
    input_filename = f"{args.statsname}-{args.testname}.csv"
    input_path = os.path.join(args.dir, input_filename)

    if not os.path.exists(input_path):
        print(f"错误: 找不到文件 {input_path}")
        sys.exit(1)

    # 3. 读取并处理文件
    # 使用 dict 缓存不同组合的文件句柄，避免重复打开文件
    file_handlers = {}
    csv_writers = {}

    try:
        with open(input_path, mode='r', encoding='utf-8') as f:
            reader = csv.DictReader(f)
            header = reader.fieldnames

            if not all(k in header for k in args.keys):
                print(f"错误: 指定的列名 {args.keys} 不在 CSV 表头中。")
                print(f"现有表头: {header}")
                sys.exit(1)

            for row in reader:
                # 提取用于区分的数值，例如: port=0, priority=1
                # 构建文件标识后缀，例如: port-0-priority-1
                suffix_parts = []
                for k in args.keys:
                    suffix_parts.append(f"{k}-{row[k]}")
                suffix = "-".join(suffix_parts)

                # 如果该组合的文件尚未打开，则创建它
                if suffix not in file_handlers:
                    output_filename = f"{args.statsname}-{args.testname}-{suffix}.csv"
                    output_path = os.path.join(args.dir, output_filename)
                    
                    fh = open(output_path, mode='w', encoding='utf-8', newline='')
                    writer = csv.DictWriter(fh, fieldnames=header)
                    writer.writeheader()
                    
                    file_handlers[suffix] = fh
                    csv_writers[suffix] = writer

                # 写入行数据
                csv_writers[suffix].writerow(row)

        print(f"成功！文件已根据 {args.keys} 拆分完成，存放在目录: {args.dir}")

    finally:
        # 关闭所有打开的文件
        for fh in file_handlers.values():
            fh.close()

if __name__ == "__main__":
    main()