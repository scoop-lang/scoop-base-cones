"""Exercise a prepared registry candidate against an isolated S3 bucket."""

import json
import sys
import tempfile
from pathlib import Path

import boto3
from moto import mock_aws
from upload import publish_candidate


@mock_aws
def check(writer, candidate):
    sys.path.insert(0, str(writer.resolve()))
    import publish

    client = boto3.client("s3", region_name="us-east-1")
    bucket = "registry"
    client.create_bucket(Bucket=bucket)
    with tempfile.TemporaryDirectory() as tmp:
        publish.publish(client, bucket, "scoop-pm", Path(tmp), "init")
    publish_candidate(client, bucket, candidate)

    (index,) = candidate.glob("packages/*/*.json")
    key = index.relative_to(candidate).as_posix()
    data = json.loads(index.read_bytes())
    (record,) = data["versions"]
    assert json.loads(publish.read_object(client, bucket, key)[0]) == data
    for item in [record, *record.get("native-archives", {}).values()]:
        archive = item["archive"]
        assert publish.read_object(client, bucket, archive)[0] == (candidate / archive).read_bytes()
    assert data["name"].encode() in publish.read_object(client, bucket, "index.html")[0]

    coordinate = f"{data['group']}:{data['name']}:{record['version']}"
    with tempfile.TemporaryDirectory() as tmp:
        publish.publish(client, bucket, "scoop-pm", Path(tmp), "yank", coordinate)
    publish_candidate(client, bucket, candidate)
    before = publish.read_object(client, bucket, key)[0]
    assert json.loads(before)["versions"][0]["yanked"]

    with tempfile.TemporaryDirectory() as tmp:
        different = Path(tmp) / key
        different.parent.mkdir(parents=True)
        record["sha256"] = "0" * 64
        different.write_text(json.dumps(data))
        try:
            publish_candidate(client, bucket, Path(tmp))
        except ValueError as error:
            assert "different content" in str(error)
        else:
            raise AssertionError("conflicting publication succeeded")
    assert publish.read_object(client, bucket, key)[0] == before


if __name__ == "__main__":
    check(Path(sys.argv[1]), Path(sys.argv[2]))
