use batch_gate::{allows, receives, Capacity, Count};

#[test]
fn both_sides() -> std::io::Result<()> {
    // Only the checkout isolation check needs a persistent marker.
    if std::env::var_os("REPAIR_CARGO_TEST_MARKER").is_some() {
        std::fs::File::create_new("trial-marker")?;
    }
    let decisions = [9, 10, 11].map(|n| {
        let count = Count::from(n);
        let cap = Capacity::from(10);
        (allows(count, cap), receives(count, cap))
    });
    assert_eq!(decisions, [(true, true), (true, true), (false, false)]);
    Ok(())
}
