#!/usr/bin/env python3
"""Local S3 protocol fixture: validates SigV4 and injects deterministic failures."""
import hashlib
import hmac
import json
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import threading
import uuid
import xml.etree.ElementTree as ET
from urllib.parse import parse_qsl, quote, unquote, urlsplit


class S3Handler(BaseHTTPRequestHandler):
    objects = {}
    uploads = {}
    part_attempts = {}
    multipart_metrics = {}
    failed_deletions = set()
    expired_completions = set()
    expired_parts = set()
    lock = threading.Lock()
    part_ready = threading.Condition(lock)

    @staticmethod
    def _singlepart_etag(data):
        return '"' + hashlib.md5(data).hexdigest() + '"'

    @staticmethod
    def _multipart_etag(parts):
        digest = hashlib.md5(b''.join(hashlib.md5(part).digest() for part in parts)).hexdigest()
        return f'"{digest}-{len(parts)}"'

    def log_message(self, *_):
        pass

    def respond(self, status, data=b'', headers=None):
        self.send_response(status)
        self.send_header('Content-Length', str(len(data)))
        for key, value in (headers or {}).items():
            self.send_header(key, value)
        self.end_headers()
        if self.command != 'HEAD':
            self.wfile.write(data)

    def respond_unlocked(self, status, data=b'', headers=None):
        """Send a prepared response without holding the shared fixture lock."""
        self.lock.release()
        try:
            return self.respond(status, data, headers)
        finally:
            self.lock.acquire()

    def authorized(self, body):
        match = re.fullmatch(r'AWS4-HMAC-SHA256 Credential=([^/]+)/([^,]+), SignedHeaders=([^,]+), Signature=([0-9a-f]+)',
                             self.headers.get('Authorization', ''))
        if not match or match[1] != 'fixture-access':
            return False
        token = self.headers.get('x-amz-security-token')
        if token is not None and token != 'fixture-session-token':
            return False
        scope = match[2]
        scope_parts = scope.split('/')
        if len(scope_parts) != 4:
            return False
        date, region, service, terminator = scope_parts
        if service != 's3' or terminator != 'aws4_request':
            return False
        amz_date = self.headers.get('x-amz-date')
        if not amz_date or not re.fullmatch(r'\d{8}T\d{6}Z', amz_date):
            return False
        if amz_date[:8] != date:
            return False
        signed_headers = match[3].split(';')
        if token is not None and 'x-amz-security-token' not in signed_headers:
            return False
        if not signed_headers:
            return False
        if any(header != header.lower() for header in signed_headers):
            return False
        if signed_headers != sorted(signed_headers):
            return False
        if len(set(signed_headers)) != len(signed_headers):
            return False
        if 'host' not in signed_headers or 'x-amz-date' not in signed_headers:
            return False
        if any(header not in self.headers for header in signed_headers):
            return False
        payload_hash = self.headers.get('x-amz-content-sha256', hashlib.sha256(body).hexdigest())
        if payload_hash != 'UNSIGNED-PAYLOAD' and payload_hash != hashlib.sha256(body).hexdigest():
            return False
        url = urlsplit(self.path)
        raw_query_pairs = []
        if url.query:
            for item in url.query.split('&'):
                if '=' in item:
                    key, value = item.split('=', 1)
                else:
                    key, value = item, ''
                raw_query_pairs.append((unquote(key), unquote(value)))
        encoded_query_pairs = [
            (quote(k, safe="~"), quote(v, safe="~"))
            for k, v in raw_query_pairs
        ]
        query = '&'.join(f'{k}={v}' for k, v in sorted(encoded_query_pairs))
        canonical_headers = ''.join(f'{key}:{" ".join(self.headers.get(key, "").split())}\n'
                                    for key in signed_headers)
        canonical = '\n'.join([self.command, url.path, query, canonical_headers, match[3], payload_hash])
        string_to_sign = '\n'.join(['AWS4-HMAC-SHA256', amz_date, scope,
                                    hashlib.sha256(canonical.encode()).hexdigest()])
        key = b'AWS4fixture-secret'
        for component in [date, region, service, terminator]:
            key = hmac.new(key, component.encode(), hashlib.sha256).digest()
        expected = hmac.new(key, string_to_sign.encode(), hashlib.sha256).hexdigest()
        return hmac.compare_digest(expected, match[4])

    def handle_request(self):
        if self.command == 'GET' and self.path.startswith('/__fixture_stats?'):
            bucket = dict(parse_qsl(urlsplit(self.path).query)).get('bucket', '')
            with self.lock:
                metrics = dict(self.multipart_metrics.get(bucket, {}))
            metrics.setdefault('init_calls', 0)
            metrics.setdefault('part_uploads', 0)
            metrics.setdefault('completed_part_reuploads', 0)
            metrics.setdefault('last_part_upload_id', '')
            return self.respond(200, json.dumps(metrics).encode())
        raw_length = self.headers.get('Content-Length', '0')
        try:
            length = int(raw_length)
        except ValueError:
            return self.respond(400)
        if length < 0:
            return self.respond(400)
        if length > 16 * 1024 * 1024:
            return self.respond(413)
        body = self.rfile.read(length) if length else b''
        url = urlsplit(self.path)
        query_params = dict(parse_qsl(url.query, keep_blank_values=True))
        # S3 canonical paths preserve key separators. Spaces rejects signatures
        # using encoded separators even though the decoded object key matches.
        if '%2F' in url.path.upper():
            return self.respond(403, b'<Error><Code>SignatureDoesNotMatch</Code></Error>')
        path = unquote(url.path)
        if path.startswith('/'):
            path = path[1:]
        bucket, _, key = path.partition('/')
        anonymous_public = bucket == 'public' and self.command in ('GET', 'HEAD') and not self.headers.get('Authorization')
        if not self.authorized(body) and not anonymous_public:
            return self.respond(403)
        if not key:
            if 'versioning' in query_params:
                value = b'<Status>Enabled</Status>' if bucket == 'versioned' else b''
                return self.respond(200, b'<VersioningConfiguration>' + value + b'</VersioningConfiguration>')
            if 'lifecycle' in query_params:
                if bucket == 'scoped-lifecycle':
                    return self.respond(403)
                if bucket == 'lifecycle-unavailable':
                    return self.respond(503)
                if bucket == 'expiry':
                    return self.respond(200, b'<LifecycleConfiguration><Rule><Status>Enabled</Status><Expiration><Days>1</Days></Expiration></Rule></LifecycleConfiguration>')
                if bucket == 'abort-only':
                    return self.respond(200, b'<LifecycleConfiguration><Rule><ID>cleanup</ID><Filter><Prefix/></Filter><Status>Enabled</Status><AbortIncompleteMultipartUpload><DaysAfterInitiation>7</DaysAfterInitiation></AbortIncompleteMultipartUpload></Rule></LifecycleConfiguration>')
                return self.respond(404)
            return self.respond(200)
        identity = (bucket, key)
        query = query_params
        with self.lock:
            if 'uploads' in query and self.command == 'POST':
                metrics = self.multipart_metrics.setdefault(bucket, {})
                metrics['init_calls'] = metrics.get('init_calls', 0) + 1
                upload_id = str(uuid.uuid4())
                self.uploads[upload_id] = {'identity': identity, 'parts': {}}
                if bucket == 'multipart-retry':
                    response = (f'<s3:InitiateMultipartUploadResult xmlns:s3="urn:fixture:s3">'
                                f'<s3:Bucket>{bucket}</s3:Bucket>'
                                f'<s3:UploadId>{upload_id}</s3:UploadId>'
                                '</s3:InitiateMultipartUploadResult>')
                    return self.respond_unlocked(200, response.encode())
                return self.respond_unlocked(200, f'<InitiateMultipartUploadResult><UploadId>{upload_id}</UploadId></InitiateMultipartUploadResult>'.encode())
            if 'uploadId' in query:
                upload_id = query['uploadId']
                upload = self.uploads.get(upload_id)
                if upload is None or upload['identity'] != identity:
                    return self.respond_unlocked(404, b'<Error><Code>NoSuchUpload</Code></Error>')
                if self.command == 'DELETE':
                    del self.uploads[upload_id]
                    return self.respond_unlocked(204)
                if self.command == 'GET':
                    parts_xml = ''.join(
                        f'<Part><PartNumber>{part_number}</PartNumber><ETag>{etag}</ETag><Size>{len(part_body)}</Size></Part>'
                        for part_number, (etag, part_body) in sorted(upload['parts'].items())
                    )
                    return self.respond_unlocked(200, f'<ListPartsResult>{parts_xml}</ListPartsResult>'.encode())
                if self.command == 'PUT':
                    try:
                        part = int(query['partNumber'])
                    except (KeyError, ValueError):
                        return self.respond_unlocked(400, b'<Error><Code>InvalidArgument</Code></Error>')
                    if part < 1:
                        return self.respond_unlocked(400, b'<Error><Code>InvalidArgument</Code></Error>')
                    if bucket == 'multipart-part-expired' and part == 2 and identity not in self.expired_parts:
                        self.expired_parts.add(identity)
                        del self.uploads[upload_id]
                        return self.respond_unlocked(404, b'<Error><Code>NoSuchUpload</Code></Error>')
                    attempt = self.part_attempts.get((upload_id, part), 0) + 1
                    self.part_attempts[upload_id, part] = attempt
                    metrics = self.multipart_metrics.setdefault(bucket, {})
                    metrics['part_uploads'] = metrics.get('part_uploads', 0) + 1
                    if part in upload['parts']:
                        metrics['completed_part_reuploads'] = metrics.get('completed_part_reuploads', 0) + 1
                    metrics['last_part_upload_id'] = upload_id
                    # Fail once after a durable first part. Retrying part 1 is
                    # forbidden so a non-resuming implementation cannot pass.
                    if bucket == 'multipart-retry' and part == 2 and attempt == 1 and 1 not in upload['parts']:
                        self.part_ready.wait_for(
                            lambda: upload_id not in self.uploads or 1 in self.uploads[upload_id]['parts'],
                            timeout=5,
                        )
                        upload = self.uploads.get(upload_id)
                        if upload is None or upload['identity'] != identity:
                            return self.respond_unlocked(404, b'<Error><Code>NoSuchUpload</Code></Error>')
                        if 1 not in upload['parts']:
                            return self.respond_unlocked(
                                500, b'<Error><Code>InternalError</Code><Message>part 1 did not arrive before retry gate</Message></Error>')
                    first_part_stored = 1 in upload['parts']
                    if bucket == 'multipart-retry' and (
                        (part == 2 and attempt == 1 and first_part_stored) or
                        (part == 1 and attempt > 1)
                    ):
                        return self.respond_unlocked(503)
                    etag = '"' + hashlib.md5(body).hexdigest() + '"'
                    upload['parts'][part] = (etag, body)
                    if part == 1:
                        self.part_ready.notify_all()
                    return self.respond_unlocked(200, headers={'ETag': etag})
                if self.command == 'POST':
                    if bucket == 'multipart-conflict' and identity not in self.expired_completions:
                        self.expired_completions.add(identity)
                        del self.uploads[upload_id]
                        return self.respond_unlocked(409,
                            b'<Error><Code>ConditionalRequestConflict</Code></Error>')
                    if bucket in ('multipart-expired', 'multipart-expired-200') and identity not in self.expired_completions:
                        self.expired_completions.add(identity)
                        del self.uploads[upload_id]
                        if bucket == 'multipart-expired-200':
                            return self.respond_unlocked(200,
                                b'<s3:Error xmlns:s3="urn:fixture:s3">'
                                b'<s3:RequestId>fixture</s3:RequestId>'
                                b'<s3:Code>NoSuchUpload</s3:Code></s3:Error>')
                        return self.respond_unlocked(404, b'<Error><Code>NoSuchUpload</Code></Error>')
                    try:
                        manifest = ET.fromstring(body)
                    except ET.ParseError:
                        return self.respond_unlocked(200, b'<Error><Code>InvalidPart</Code></Error>')

                    def local_name(tag):
                        return tag.rsplit('}', 1)[-1]

                    def child_text(element, name):
                        for child in list(element):
                            if local_name(child.tag) == name:
                                return child.text
                        return None

                    if local_name(manifest.tag) != 'CompleteMultipartUpload':
                        return self.respond_unlocked(200, b'<Error><Code>InvalidPart</Code></Error>')
                    parts = [element for element in list(manifest) if local_name(element.tag) == 'Part']
                    if not parts:
                        return self.respond_unlocked(200, b'<Error><Code>InvalidPart</Code></Error>')

                    values = []
                    previous_part_number = 0
                    for part in parts:
                        part_number_text = child_text(part, 'PartNumber')
                        etag_text = child_text(part, 'ETag')
                        if part_number_text is None or etag_text is None:
                            return self.respond_unlocked(200, b'<Error><Code>InvalidPart</Code></Error>')
                        try:
                            part_number = int(part_number_text)
                        except (TypeError, ValueError):
                            return self.respond_unlocked(200, b'<Error><Code>InvalidPart</Code></Error>')
                        if part_number <= previous_part_number:
                            return self.respond_unlocked(200, b'<Error><Code>InvalidPartOrder</Code></Error>')
                        previous_part_number = part_number
                        stored = upload['parts'].get(part_number)
                        if stored is None or stored[0] != etag_text:
                            return self.respond_unlocked(200, b'<Error><Code>InvalidPart</Code></Error>')
                        values.append(stored[1])
                    if self.headers.get('If-None-Match') == '*' and identity in self.objects:
                        return self.respond_unlocked(412)
                    completed_body = b''.join(values)
                    multipart_etag = self._multipart_etag(values)
                    self.objects[identity] = {
                        'body': completed_body,
                        'etag': multipart_etag,
                    }
                    del self.uploads[upload_id]
                    if bucket == 'multipart-ambiguous':
                        return self.respond_unlocked(503)
                    complete_result = (
                        b'<CompleteMultipartUploadResult>'
                        b'<ETag>' + multipart_etag.encode('ascii') + b'</ETag>'
                        b'</CompleteMultipartUploadResult>'
                    )
                    return self.respond_unlocked(200, complete_result)
            if self.command == 'PUT':
                if self.headers.get('If-None-Match') == '*' and identity in self.objects:
                    return self.respond_unlocked(412)
                etag = self._singlepart_etag(body)
                self.objects[identity] = {'body': body, 'etag': etag}
                return self.respond_unlocked(200, headers={'ETag': etag})
            if self.command == 'DELETE':
                if bucket == 'delete-retry' and '/recordings/' in key and identity not in self.failed_deletions:
                    self.failed_deletions.add(identity)
                    return self.respond_unlocked(503)
                current = self.objects.get(identity)
                condition = self.headers.get('If-Match')
                if current is None:
                    current_etag = None
                elif isinstance(current, dict):
                    current_etag = current['etag']
                else:
                    current_etag = self._singlepart_etag(current)
                if condition == '*':
                    if current_etag is None:
                        return self.respond_unlocked(412)
                elif condition and current_etag is not None and condition != current_etag:
                    return self.respond_unlocked(412)
                self.objects.pop(identity, None)
                return self.respond_unlocked(204)
            entry = self.objects.get(identity)
            if bucket == 'put-race' and self.command == 'HEAD' and '/recordings/' in key and entry is None:
                race_body = b'concurrent destination'
                self.objects[identity] = {'body': race_body, 'etag': self._singlepart_etag(race_body)}
                return self.respond_unlocked(404)
        if entry is None:
            return self.respond(404)
        if isinstance(entry, dict):
            value = entry['body']
            etag = entry['etag']
        else:
            value = entry
            etag = self._singlepart_etag(value)
        condition = self.headers.get('If-Match')
        if condition and condition != '*' and condition != etag:
            return self.respond(412)
        if bucket == 'corrupt' and '/recordings/' in key and self.command == 'GET':
            if value:
                value = bytes([value[0] ^ 0x01]) + value[1:]
        requested_range = self.headers.get('Range')
        if requested_range:
            total_length = len(value)
            bounded = re.fullmatch(r'bytes=(\d+)-(\d+)', requested_range)
            open_ended = re.fullmatch(r'bytes=(\d+)-', requested_range)
            suffix = re.fullmatch(r'bytes=-(\d+)', requested_range)
            if bounded:
                start, end = map(int, bounded.groups())
                if start > end or start >= total_length:
                    return self.respond(416)
                end = min(end, total_length - 1)
            elif open_ended:
                start = int(open_ended.group(1))
                if start >= total_length:
                    return self.respond(416)
                end = total_length - 1
            elif suffix:
                suffix_length = int(suffix.group(1))
                if suffix_length <= 0 or total_length == 0:
                    return self.respond(416)
                if suffix_length >= total_length:
                    start = 0
                else:
                    start = total_length - suffix_length
                end = total_length - 1
            else:
                return self.respond(416)
            return self.respond(206, value[start:end+1], {
                'Content-Range': f'bytes {start}-{end}/{total_length}', 'ETag': etag})
        return self.respond(200, value, {'ETag': etag})

    do_GET = handle_request
    do_HEAD = handle_request
    do_PUT = handle_request
    do_POST = handle_request
    do_DELETE = handle_request


def main():
    with tempfile.TemporaryDirectory(prefix='lightnvr-s3-fixture-') as directory:
        credential = Path(directory) / 'fixture'
        credential.write_text('{"access_key_id":"fixture-access","secret_access_key":"fixture-secret","session_token":"fixture-session-token"}')
        credential.chmod(0o600)
        server = ThreadingHTTPServer(('127.0.0.1', 0), S3Handler)
        threading.Thread(target=server.serve_forever, daemon=True).start()
        env = dict(os.environ, LIGHTNVR_ARCHIVE_CREDENTIALS_DIR=directory,
                   LIGHTNVR_ARCHIVE_ALLOW_HTTP='1',
                   LIGHTNVR_TEST_S3_ENDPOINT=f'http://127.0.0.1:{server.server_port}')
        try:
            result = subprocess.run(sys.argv[1:], env=env, timeout=120)
        finally:
            server.shutdown()
            server.server_close()
        return result.returncode


if __name__ == '__main__':
    sys.exit(main())
