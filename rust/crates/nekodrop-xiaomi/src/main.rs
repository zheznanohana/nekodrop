// SPDX-License-Identifier: GPL-2.0-only
#[tokio::main]
async fn main() -> nekodrop_xiaomi::Result<()> {
    let opts = nekodrop_plugin_sdk::PluginLaunchOptions::parse(
        &std::env::args().skip(1).collect::<Vec<_>>(),
    );
    if opts.extra_args.iter().any(|s| s == "--selftest") {
        nekodrop_xiaomi::selftest()?;
        println!("PASS Xiaomi QR control");
        return Ok(());
    }
    if opts.save_folder.is_empty() {
        return Err("missing save folder".into());
    }
    if opts.extra_args.iter().any(|s| s == "--lyra") {
        return nekodrop_xiaomi::lyra::run(opts).await;
    }
    nekodrop_xiaomi::run(opts.address.parse()?, opts.save_folder.into()).await
}
