"""Publish an already packaged Cone using the upstream registry writer."""

import argparse
import json
import os
import sys
import tempfile
from pathlib import Path

import boto3
from botocore.config import Config
from botocore.exceptions import ClientError


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("writer", type=Path)
    parser.add_argument("candidate", type=Path)
    args = parser.parse_args()
    sys.path.insert(0, str(args.writer.resolve()))
    endpoint = os.environ["R2_ENDPOINT_URL"]
    if endpoint == "REPLACE_ME" or not endpoint:
        raise ValueError("Set the R2_ENDPOINT_URL repository variable")
    bucket = os.environ["R2_BUCKET_NAME"]
    client = boto3.client(
        "s3",
        endpoint_url=endpoint,
        region_name="auto",
        config=Config(
            signature_version="s3v4",
            request_checksum_calculation="when_required",
            response_checksum_validation="when_required",
        ),
    )
    publish_candidate(client, bucket, args.candidate)


def publish_candidate(client, bucket, candidate):
    import publish

    (index,) = candidate.glob("packages/*/*.json")
    key = index.relative_to(candidate).as_posix()
    (record,) = json.loads(index.read_bytes())["versions"]
    current, _ = publish.read_object(client, bucket, key)
    prior = (
        next(
            (v for v in json.loads(current)["versions"] if v["version"] == record["version"]),
            None,
        )
        if current
        else None
    )
    if prior is None:
        with tempfile.TemporaryDirectory() as tmp:
            publish.publish(
                client,
                bucket,
                "scoop-pm",
                Path(tmp),
                "add",
                candidate / record["archive"],
            )
    elif {k: v for k, v in prior.items() if k != "yanked"} != {
        k: v for k, v in record.items() if k != "yanked"
    }:
        raise ValueError(f"{key} already contains different content for {record['version']}")
    else:
        print(f"{key} already contains the same version and archives")
    # All packages share index.html. Rebuild from fresh indexes after a concurrent write.
    for attempt in range(3):
        try:
            with tempfile.TemporaryDirectory() as tmp:
                publish.publish(client, bucket, "scoop-pm", Path(tmp), "site")
            break
        except ValueError as error:
            cause = error.__cause__
            if (
                attempt == 2
                or not isinstance(cause, ClientError)
                or cause.response["ResponseMetadata"]["HTTPStatusCode"] not in (409, 412)
            ):
                raise
            print("Registry homepage changed during publication. Refreshing from current indexes.")
    print(f"Published {key} version {record['version']}")


if __name__ == "__main__":
    main()
