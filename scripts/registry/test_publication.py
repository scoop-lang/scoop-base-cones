"""Exercise a prepared registry candidate against an isolated S3 bucket."""

import json
import sys
import tempfile
from pathlib import Path
from unittest.mock import patch

import boto3
from moto import mock_aws
from upload import publish_candidate


def check_catalog_retry(client, bucket, candidate, key):
    import publish

    page = b'<meta name="scoop-registry-catalog" content="packages.json">'
    put = client.put_object
    put(Bucket=bucket, Key="index.html", Body=page)
    # The sparse write succeeded, but the search catalog still points at
    # the old website entries. Retry after a simultaneous site edit.
    entry = {"path": key, "icon": "box", "color": "gold", "category": "tools"}
    previous = {"schema": 1, "packages": [entry]}
    old = put(Bucket=bucket, Key="packages.json", Body=json.dumps(previous).encode())

    def concurrent_publish(**kwargs):
        if kwargs["Key"] == "packages.json" and kwargs.get("IfMatch") == old["ETag"]:
            entry["color"] = "cyan"
            put(Bucket=bucket, Key="packages.json", Body=json.dumps(previous).encode())
        return put(**kwargs)

    with patch.object(client, "put_object", side_effect=concurrent_publish) as writes:
        publish_candidate(client, bucket, candidate)

    assert [call.kwargs["Key"] for call in writes.call_args_list] == ["packages.json"] * 2
    assert publish.read_object(client, bucket, "index.html")[0] == page
    result = json.loads(publish.read_object(client, bucket, "packages.json")[0])
    assert (result["schema"], result["search"]) == (1, 1)
    (item,) = result["packages"]
    assert all(item[k] == v for k, v in entry.items())
    assert item["versions"][0]["yanked"]
    with patch.object(client, "put_object") as writes:
        publish_candidate(client, bucket, candidate)
        writes.assert_not_called()


@mock_aws
def check(writer, candidate):
    sys.path.insert(0, str(writer.resolve()))
    import publish

    client = boto3.client("s3", region_name="us-east-1")
    bucket = "registry"
    client.create_bucket(Bucket=bucket)
    with tempfile.TemporaryDirectory() as tmp:
        publish.publish(client, bucket, "scoop-pm", Path(tmp), "init")
    # Another package refreshes the homepage between the read and conditional write.
    put = client.put_object
    generated = publish.render([]).encode()
    old = put(Bucket=bucket, Key="index.html", Body=generated)

    def concurrent_refresh(**kwargs):
        if kwargs["Key"] == "index.html" and kwargs.get("IfMatch") == old["ETag"]:
            put(Bucket=bucket, Key="index.html", Body=generated + b"\n")
        return put(**kwargs)

    with patch.object(client, "put_object", side_effect=concurrent_refresh) as writes:
        publish_candidate(client, bucket, candidate)

    (index,) = candidate.glob("packages/*/*.json")
    key = index.relative_to(candidate).as_posix()
    keys = [call.kwargs["Key"] for call in writes.call_args_list]
    assert keys.count("index.html") == 2
    assert keys.count(key) == 1
    data = json.loads(index.read_bytes())
    (record,) = data["versions"]
    assert json.loads(publish.read_object(client, bucket, key)[0]) == data
    for item in [record, *record.get("native-archives", {}).values()]:
        archive = item["archive"]
        assert keys.count(archive) == 1
        assert publish.read_object(client, bucket, archive)[0] == (candidate / archive).read_bytes()
    assert data["name"].encode() in publish.read_object(client, bucket, "index.html")[0]
    detail = f"metadata/{data['group']}/{data['name']}/{record['version']}.json"
    assert keys.index(detail) < keys.index(key) < keys.index("packages.json")
    assert publish.read_object(client, bucket, detail)[0] == (candidate / detail).read_bytes()
    catalog = json.loads(publish.read_object(client, bucket, "packages.json")[0])
    assert catalog == json.loads((candidate / "packages.json").read_bytes())
    assert catalog["search"] == 1
    (entry,) = catalog["packages"]
    metadata = json.loads((candidate / detail).read_bytes())["metadata"]
    assert (entry["group"], entry["name"]) == (data["group"], data["name"])
    assert entry["versions"][0]["version"] == record["version"]
    for field in ("description", "categories", "keywords"):
        assert entry[field] == metadata[field]
    assert metadata["authors"]

    coordinate = f"{data['group']}:{data['name']}:{record['version']}"
    with tempfile.TemporaryDirectory() as tmp:
        publish.publish(client, bucket, "scoop-pm", Path(tmp), "yank", coordinate)
    check_catalog_retry(client, bucket, candidate, key)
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
