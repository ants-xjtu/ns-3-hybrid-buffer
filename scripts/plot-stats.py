import pandas as pd
import matplotlib.pyplot as plt
import argparse
import os
import matplotlib as mpl

def main():
    # 1. 配置命令行参数
    parser = argparse.ArgumentParser(description="支持多列绘制的通用 CSV 画图工具")
    parser.add_argument("-f", "--file", required=True, help="要读取的 CSV 文件路径")
    parser.add_argument("-x", "--x_axis", default="time", help="X 轴对应的列名 (默认: time)")
    # nargs='+' 允许接收多个 Y 轴列名，例如: -y col1 col2 col3
    parser.add_argument("-y", "--y_axes", required=True, nargs='+', help="一个或多个 Y 轴列名")
    parser.add_argument("-o", "--output", help="保存的图片文件名 (可选)")
    parser.add_argument("--title", help="图表标题 (可选)")

    args = parser.parse_args()

    # 2. 读取数据
    try:
        df = pd.read_csv(args.file)
    except Exception as e:
        print(f"读取文件失败: {e}")
        return

    # 3. 绘图设置
    plt.figure(figsize=(12, 7))
    mpl.rcParams['agg.path.chunksize'] = 10000

    # 检查 X 轴是否存在
    if args.x_axis not in df.columns:
        print(f"错误: X 轴列名 '{args.x_axis}' 不存在。")
        return

    # 4. 循环绘制多个 Y 轴数据
    plotted_count = 0
    for y_col in args.y_axes:
        if y_col in df.columns:
            plt.plot(df[args.x_axis], df[y_col], label=y_col, linewidth=1.5)
            plotted_count += 1
        else:
            print(f"警告: 列名 '{y_col}' 不存在，已跳过。")

    if plotted_count == 0:
        print("错误: 没有找到任何有效的 Y 轴列名进行绘制。")
        return

    # 5. 图表美化
    title = args.title if args.title else f"Multi-column Analysis\n({os.path.basename(args.file)})"
    plt.title(title, fontsize=14)
    plt.xlabel(args.x_axis, fontsize=12)
    plt.ylabel("Value", fontsize=12)
    plt.grid(True, linestyle='--', alpha=0.6)
    plt.legend(loc='best') # 自动寻找最佳图例位置
    plt.ylim(bottom=0)

    # 6. 保存图片
    if args.output:
        save_path = args.output
    else:
        # 如果未指定输出名，用 Y 轴列名拼接作为文件名
        y_label_str = "_".join(args.y_axes[:3]) # 最多取前三个列名，防止文件名过长
        base_name = os.path.splitext(args.file)[0]
        save_path = f"{base_name}_{y_label_str}.png"

    plt.savefig(save_path, dpi=300, bbox_inches='tight')
    print(f"成功！已将 {plotted_count} 列数据绘制到: {save_path}")

if __name__ == "__main__":
    main()