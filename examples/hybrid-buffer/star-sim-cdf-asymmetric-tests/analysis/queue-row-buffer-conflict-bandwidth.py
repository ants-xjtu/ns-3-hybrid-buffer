import os
import pandas as pd
import matplotlib.pyplot as plt
import argparse

def process_hbm_throughput(root_dir, prefix, interval, mode):
    average_total_rates = {}
    time_series_data = {}

    for dirname in os.listdir(root_dir):
        if dirname.startswith(prefix):
            suffix = dirname[len(prefix):]
            if suffix.startswith("-"):
                suffix = suffix[1:]

            # Process suffix based on mode
            if mode == 'tc1-07':
                try:
                    part1, part2 = map(int, suffix.split('-'))
                    suffix_value = part1 * part2
                except ValueError:
                    print(f"Warning: Invalid suffix format '{suffix}' ignored.")
                    continue
            elif mode == 'tc1-05':
                try:
                    suffix_value = int(suffix)
                except ValueError:
                    print(f"Warning: Invalid suffix format '{suffix}' ignored.")
                    continue
            
            filename = f"hbm-throughput-test-{mode}.csv"
            full_path = os.path.join(root_dir, dirname, filename)
            
            if os.path.isfile(full_path):
                df = pd.read_csv(full_path)
                df['total_rate'] = df['read_rate'] + df['write_rate']
                average_total_rate = df['total_rate'].mean()
                
                average_total_rates[suffix_value] = average_total_rate
                time_series_data[suffix_value] = df
            else:
                print(f"Warning: CSV file '{full_path}' does not exist.")

    sorted_average_total_rates = dict(sorted(average_total_rates.items()))

    plt.figure(figsize=(10, 6))
    plt.plot(list(sorted_average_total_rates.keys()), list(sorted_average_total_rates.values()), marker='o')
    plt.xlabel('Suffix')
    plt.ylabel('Average Total Throughput')
    plt.title(f'Average Total Throughput vs Suffix ({mode})')
    plt.grid(True)
    png = prefix + f"-average_total_throughput_{mode}.png"
    plt.savefig(os.path.join(root_dir + '/fig', png))

    plt.figure(figsize=(10, 6))
    for suffix, df in time_series_data.items():
        df['interval'] = (df['start'] // interval) * interval
        df_avg = df.groupby('interval')['total_rate'].mean().reset_index()
        plt.plot(df_avg['interval'], df_avg['total_rate'], label=f'Suffix {suffix}')
    
    plt.xlabel('Time')
    plt.ylabel('Total Throughput')
    plt.title(f'Total Throughput vs Time for Each Directory ({mode})')
    plt.legend()
    plt.grid(True)
    png = prefix + f"-throughput_vs_time_smoothed_{mode}.png"
    plt.savefig(os.path.join(root_dir + '/fig', png))

def process_dram_row_buffer(root_dir, prefix, interval, mode):
    average_read_miss_rates = {}
    time_series_read_miss_data = {}
    average_write_miss_rates = {}
    time_series_write_miss_data = {}

    for dirname in os.listdir(root_dir):
        if dirname.startswith(prefix):
            suffix = dirname[len(prefix):]
            if suffix.startswith("-"):
                suffix = suffix[1:]

            # Process suffix based on mode
            if mode == 'tc1-07':
                try:
                    part1, part2 = map(int, suffix.split('-'))
                    suffix_value = part1 * part2
                except ValueError:
                    print(f"Warning: Invalid suffix format '{suffix}' ignored.")
                    continue
            elif mode == 'tc1-05':
                try:
                    suffix_value = int(suffix)
                except ValueError:
                    print(f"Warning: Invalid suffix format '{suffix}' ignored.")
                    continue
            
            filename = f"dram-row-buffer-test-{mode}.csv"
            full_path = os.path.join(root_dir, dirname, filename)
            
            if os.path.isfile(full_path):
                df = pd.read_csv(full_path)
                df['read_miss_rate'] = df['row_buffer_read_miss'] / df['row_buffer_read_access']
                df['write_miss_rate'] = df['row_buffer_write_miss'] / df['row_buffer_write access']
                
                average_read_miss_rate = df['read_miss_rate'].mean()
                average_write_miss_rate = df['write_miss_rate'].mean()
                
                average_read_miss_rates[suffix_value] = average_read_miss_rate
                time_series_read_miss_data[suffix_value] = df

                average_write_miss_rates[suffix_value] = average_write_miss_rate
                time_series_write_miss_data[suffix_value] = df
            else:
                print(f"Warning: CSV file '{full_path}' does not exist.")

    sorted_average_read_miss_rates = dict(sorted(average_read_miss_rates.items()))
    sorted_average_write_miss_rates = dict(sorted(average_write_miss_rates.items()))

    plt.figure(figsize=(10, 6))
    plt.plot(list(sorted_average_read_miss_rates.keys()), list(sorted_average_read_miss_rates.values()), marker='o')
    plt.xlabel('Suffix')
    plt.ylabel('Average Read Miss Rate')
    plt.title(f'Average Read Miss Rate vs Suffix ({mode})')
    plt.grid(True)
    png = prefix + f"-average_read_miss_rate_{mode}.png"
    plt.savefig(os.path.join(root_dir + '/fig', png))

    plt.figure(figsize=(10, 6))
    for suffix, df in time_series_read_miss_data.items():
        df['interval'] = (df['time'] // interval) * interval
        df_avg = df.groupby('interval')['read_miss_rate'].mean().reset_index()
        plt.plot(df_avg['interval'], df_avg['read_miss_rate'], label=f'Suffix {suffix}')
    
    plt.xlabel('Time')
    plt.ylabel('Read Miss Rate')
    plt.title(f'Read Miss Rate vs Time for Each Directory ({mode})')
    plt.legend()
    plt.grid(True)
    png = prefix + f"-read_miss_rate_vs_time_{mode}.png"
    plt.savefig(os.path.join(root_dir + '/fig', png))

    plt.figure(figsize=(10, 6))
    plt.plot(list(sorted_average_write_miss_rates.keys()), list(sorted_average_write_miss_rates.values()), marker='o')
    plt.xlabel('Suffix')
    plt.ylabel('Average Write Miss Rate')
    plt.title(f'Average Write Miss Rate vs Suffix ({mode})')
    plt.grid(True)
    png = prefix + f"-average_write_miss_rate_{mode}.png"
    plt.savefig(os.path.join(root_dir + '/fig', png))

    plt.figure(figsize=(10, 6))
    for suffix, df in time_series_write_miss_data.items():
        df['interval'] = (df['time'] // interval) * interval
        df_avg = df.groupby('interval')['write_miss_rate'].mean().reset_index()
        plt.plot(df_avg['interval'], df_avg['write_miss_rate'], label=f'Suffix {suffix}')
    
    plt.xlabel('Time')
    plt.ylabel('Write Miss Rate')
    plt.title(f'Write Miss Rate vs Time for Each Directory ({mode})')
    plt.legend()
    plt.grid(True)
    png = prefix + f"-write_miss_rate_vs_time_{mode}.png"
    plt.savefig(os.path.join(root_dir + '/fig', png))

def process_packet_delay(root_dir, prefix, interval, mode):
    average_delays = {}
    delays_median = {}
    delays_90th = {}
    delays_99th = {}
    time_series_data = {}

    for dirname in os.listdir(root_dir):
        if dirname.startswith(prefix):
            suffix = dirname[len(prefix):]
            if suffix.startswith("-"):
                suffix = suffix[1:]

            # Process suffix based on mode
            if mode == 'tc1-07':
                try:
                    part1, part2 = map(int, suffix.split('-'))
                    suffix_value = part1 * part2
                except ValueError:
                    print(f"Warning: Invalid suffix format '{suffix}' ignored.")
                    continue
            elif mode == 'tc1-05':
                try:
                    suffix_value = int(suffix)
                except ValueError:
                    print(f"Warning: Invalid suffix format '{suffix}' ignored.")
                    continue

            filename = f"packet-delay-test-{mode}.csv"
            full_path = os.path.join(root_dir, dirname, filename)
            
            if os.path.isfile(full_path):
                df = pd.read_csv(full_path)
                average_delay = df['read_latency'].mean()
                delay_median = df['read_latency'].median()
                delay_90th = df['read_latency'].quantile(0.9)
                delay_99th = df['read_latency'].quantile(0.99, interpolation='lower')
                
                average_delays[suffix_value] = average_delay
                delays_median[suffix_value] = delay_median
                delays_90th[suffix_value] = delay_90th
                delays_99th[suffix_value] = delay_99th
                time_series_data[suffix_value] = df
            else:
                print(f"Warning: CSV file '{full_path}' does not exist.")

    sorted_average_delays = dict(sorted(average_delays.items()))
    sorted_delays_median = dict(sorted(delays_median.items()))
    sorted_delays_90th = dict(sorted(delays_90th.items()))
    sorted_delays_99th = dict(sorted(delays_99th.items()))

    plt.figure(figsize=(10, 6))
    plt.plot(list(sorted_average_delays.keys()), list(sorted_average_delays.values()), marker='o', label='Average Delay')
    plt.plot(list(sorted_delays_median.keys()), list(sorted_delays_median.values()), marker='o', label='Median Delay')
    plt.plot(list(sorted_delays_90th.keys()), list(sorted_delays_90th.values()), marker='o', label='90th Percentile Delay')
    plt.plot(list(sorted_delays_99th.keys()), list(sorted_delays_99th.values()), marker='o', label='99th Percentile Delay')
    plt.xlabel('Suffix')
    plt.ylabel('Delay (Latency)')
    plt.title(f'Packet Delay (Average, Median, 90th, 99th) vs Suffix ({mode})')
    plt.legend()
    plt.grid(True)
    png = prefix + f"-packet_delay_vs_suffix_{mode}.png"
    plt.savefig(os.path.join(root_dir + '/fig', png))

    plt.figure(figsize=(10, 6))
    for suffix, df in time_series_data.items():
        df['interval'] = (df['time'] // interval) * interval
        df_avg = df.groupby('interval')['read_latency'].mean().reset_index()
        plt.plot(df_avg['interval'], df_avg['read_latency'], label=f'Suffix {suffix}')
    
    plt.xlabel('Time')
    plt.ylabel('Read Latency')
    plt.title(f'Read Latency vs Time for Each Directory ({mode})')
    plt.legend()
    plt.grid(True)
    png = prefix + f"-read_latency_vs_time_{mode}.png"
    plt.savefig(os.path.join(root_dir + '/fig', png))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="Process some directories.")
    parser.add_argument('root_dir', type=str, help='The root directory to search in')
    parser.add_argument('prefix', type=str, help='The prefix of the directories to search for')
    parser.add_argument('interval', type=float, help='The time interval for averaging')
    parser.add_argument('mode', type=str, help='The mode to use (tc1-05 or tc1-07)')
    args = parser.parse_args()

    process_hbm_throughput(args.root_dir, args.prefix, args.interval, args.mode)
    process_dram_row_buffer(args.root_dir, args.prefix, args.interval, args.mode)
    process_packet_delay(args.root_dir, args.prefix, args.interval, args.mode)
