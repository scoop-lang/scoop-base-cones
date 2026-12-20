use ciborium::Value;
use serde::{Deserialize, Serialize, de::DeserializeOwned};
use std::{hint::black_box, time::Instant};

#[derive(Serialize, Deserialize)]
struct Reading {
    id: i64,
    name: String,
    active: bool,
    samples: Vec<i32>,
}

fn encode<T: Serialize>(value: &T) -> Vec<u8> {
    let mut bytes = Vec::new();
    ciborium::into_writer(value, &mut bytes).unwrap();
    bytes
}

fn encode_into<T: Serialize>(value: &T, buffer: &mut [u8]) -> usize {
    let len = buffer.len();
    let mut remaining = buffer;
    ciborium::into_writer(value, &mut remaining).unwrap();
    len - remaining.len()
}

fn decode<T: DeserializeOwned>(mut bytes: &[u8]) -> T {
    let value = ciborium::from_reader(&mut bytes).unwrap();
    assert!(bytes.is_empty());
    value
}

fn measure(name: &str, operation: &str, mut run: impl FnMut() -> i64) {
    let mut count = 1;
    let mut warm = true;
    let mut samples = 0;
    while samples < 9 {
        let start = Instant::now();
        let mut sum = 0;
        for _ in 0..count {
            sum += black_box(run());
        }
        let ns = start.elapsed().as_nanos();
        if warm {
            if ns < 20_000_000 {
                count *= 2;
            } else {
                warm = false;
            }
        } else {
            println!("{name} {operation} {count} {ns} {sum}");
            samples += 1;
        }
    }
}

fn bench<T: Serialize + DeserializeOwned>(
    name: &str,
    value: T,
    fixtures: bool,
    probe: impl Fn(&T) -> i64,
) {
    let bytes = encode(&value);
    assert_eq!(encode(&decode::<T>(&bytes)), bytes);
    let mut buffer = vec![0; bytes.len()];
    assert_eq!(encode_into(&value, &mut buffer), bytes.len());
    assert_eq!(buffer, bytes);
    if fixtures {
        std::fs::write(format!("{name}.cbor"), bytes).unwrap();
        return;
    }
    measure(name, "encode", || {
        let out = black_box(encode(black_box(&value)));
        out.len() as i64 + out[0] as i64
    });
    measure(name, "into", || {
        let written = encode_into(black_box(&value), black_box(&mut buffer));
        written as i64 + black_box(&buffer)[0] as i64
    });
    measure(name, "decode", || {
        let decoded = black_box(decode::<T>(black_box(&bytes)));
        probe(&decoded)
    });
}

fn main() {
    let fixtures = std::env::args().nth(1).as_deref() == Some("--fixtures");
    let integers: Vec<i64> = (0..4096).map(|i| i * 100003 - 200000000).collect();
    bench("integers", integers, fixtures, |xs| xs[2048]);

    let records: Vec<Reading> = (0..256)
        .map(|i| Reading {
            id: i as i64,
            name: format!("测点-{i}"),
            active: i % 2 == 0,
            samples: vec![i, -i, 1024, 65536],
        })
        .collect();
    let tree: Value = decode(&encode(&records));
    bench("records", records, fixtures, |xs| xs[128].samples[1] as i64);
    bench("tree", tree, fixtures, |v| {
        v.as_array().unwrap().len() as i64
    });
    let bytes = Value::Bytes((0..262144).map(|i| i as u8).collect());
    bench("blob", bytes, fixtures, |v| {
        v.as_bytes().unwrap().len() as i64
    });
}
