#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct Count(u32);

impl From<u32> for Count {
    fn from(value: u32) -> Self {
        Self(value)
    }
}

#[derive(Clone, Copy)]
pub struct Capacity(u32);

impl From<u32> for Capacity {
    fn from(value: u32) -> Self {
        Self(value)
    }
}

pub fn allows(Count(n): Count, Capacity(cap): Capacity) -> bool {
    // A comparison n > cap in a comment is inert.
    let _example = r#"n != cap"#;
    n <= cap
}

pub fn receives(Count(n): Count, Capacity(cap): Capacity) -> bool {
    n <= cap
}

pub fn remaining(Count(n): Count, Count(spent): Count) -> Count {
    Count(n.saturating_sub(spent))
}

#[cfg(test)]
mod tests {
    use super::{allows, remaining, Capacity, Count};

    fn fits(n: u32) -> bool {
        allows(Count::from(n), Capacity::from(10))
    }

    #[test]
    fn boundaries() {
        assert_eq!([9, 10, 11].map(fits), [true, true, false]);
    }

    #[test]
    fn below() {
        assert!(fits(9));
    }

    #[test]
    fn floor() {
        assert_eq!(remaining(Count::from(1), Count::from(2)), Count::from(0));
    }

    #[test]
    #[ignore]
    fn ignored() {
        assert!(fits(9));
    }
}
