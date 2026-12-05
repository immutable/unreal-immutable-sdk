// Generates golden.json: the expected output of every wallet digest/encoding, computed by viem.
// viem is the oracle because the TS SDK (ts-immutable-sdk packages/wallet) is built on it; the helpers below
// mirror packages/wallet/src/zkEvm/{walletHelpers,sequenceCompat}.ts at 06508eb3a call for call.
//
//   VIEM_DIR=/path/to/node_modules/viem node Tests/passport/golden/gen.mjs > Tests/passport/golden/golden.json
// (viem 2.18.x; `npm i viem@2.18.8` in a scratch dir works.) Output is deterministic. Re-run when the TS SDK changes.
import { createRequire } from 'node:module';
import path from 'node:path';

const viemDir = process.env.VIEM_DIR;
if (!viemDir) { console.error('set VIEM_DIR to a viem 2.18.x package directory'); process.exit(1); }
const require = createRequire(path.join(viemDir, 'package.json'));
const {
  keccak256, encodePacked, encodeAbiParameters, parseAbiParameters, encodeFunctionData, toBytes, toHex,
  hashMessage, hashTypedData, getAddress,
} = require(path.join(viemDir, '_cjs/index.js'));

// ---- mirrors of the TS SDK helpers ----
const META = parseAbiParameters('(bool delegateCall, bool revertOnError, uint256 gasLimit, address target, uint256 value, bytes data)[]');
const EXECUTE_ABI = [{
  type: 'function', name: 'execute', stateMutability: 'nonpayable', outputs: [],
  inputs: [
    { name: '_txs', type: 'tuple[]', components: [
      { type: 'bool', name: 'delegateCall' }, { type: 'bool', name: 'revertOnError' }, { type: 'uint256', name: 'gasLimit' },
      { type: 'address', name: 'target' }, { type: 'uint256', name: 'value' }, { type: 'bytes', name: 'data' }] },
    { type: 'uint256', name: '_nonce' }, { type: 'bytes', name: '_signature' }],
}];
const norm = (txs) => txs.map((t) => ({
  delegateCall: t.delegateCall === true, revertOnError: t.revertOnError === true, gasLimit: BigInt(t.gasLimit ?? 0),
  target: t.to, value: BigInt(t.value ?? 0), data: t.data ?? '0x',
}));
const digestOf = (nonce, n) => keccak256(encodeAbiParameters([{ type: 'uint256' }, ...META], [nonce, n]));
const subDigest = (chainId, wallet, digest) => encodePacked(['string', 'uint256', 'address', 'bytes32'], ['\x19\x01', chainId, wallet, digest]);
const PART = { EOA: 0, ADDRESS: 1, DYNAMIC: 2 };
const encodeSeq = ({ threshold, signers }) => {
  const parts = signers.map((s) => {
    const weight = Number(s.weight);
    if (s.address && s.signature === undefined) return encodePacked(['uint8', 'uint8', 'address'], [PART.ADDRESS, weight, s.address]);
    if (s.isDynamic) {
      const sb = toBytes(s.signature);
      return encodePacked(['uint8', 'uint8', 'address', 'uint16', 'bytes'], [PART.DYNAMIC, weight, getAddress(s.address), sb.length, toHex(sb)]);
    }
    return encodePacked(['uint8', 'uint8', 'bytes'], [PART.EOA, weight, s.signature]);
  });
  return encodePacked(['uint16', ...new Array(parts.length).fill('bytes')], [threshold, ...parts]);
};
const decodeSeq = (sig) => {
  const bytes = toBytes(sig);
  const signers = [];
  for (let i = 2; i < bytes.length;) {
    const type = bytes[i++]; const weight = bytes[i++];
    if (type === 0) { signers.push({ unrecovered: true, weight, signature: toHex(bytes.slice(i, i + 66)), isDynamic: false }); i += 66; }
    else if (type === 1) { signers.push({ weight, address: getAddress(toHex(bytes.slice(i, i + 20))) }); i += 20; }
    else if (type === 2) {
      const address = getAddress(toHex(bytes.slice(i, i + 20))); i += 20;
      const size = (bytes[i] << 8) | bytes[i + 1]; i += 2;
      signers.push({ unrecovered: true, weight, signature: toHex(bytes.slice(i, i + size)), address, isDynamic: true }); i += size;
    } else throw new Error('bad part');
  }
  return signers;
};
const pack = (sig65, owner, relayerSig) => {
  const relayerSigners = decodeSeq(`0x0000${relayerSig}`);
  const all = [...relayerSigners, { isDynamic: false, unrecovered: true, weight: 1, signature: `${sig65}02`, address: owner }];
  all.sort((a, b) => { const x = BigInt(a.address ?? 0), y = BigInt(b.address ?? 0); return x <= y ? -1 : 1; });
  return encodeSeq({ threshold: 2, signers: all });
};

// ---- inputs ----
const hex = (n, f) => `0x${Array.from({ length: n }, (_, i) => ((i * 7 + f) % 256).toString(16).padStart(2, '0')).join('')}`;
const WALLET = '0x6A1d6e4F5d3b7Ac2c1A0b6F2d5e9F8aB7C3D2E10'.toLowerCase();
const A = '0x1111111111111111111111111111111111111111';
const B = '0xA0b86991c6218b36c1d19D4a2e9Eb0cE3606eB48';
const txsets = [
  { name: 'native transfer, no data', chainId: '13473', nonce: '0', txs: [{ to: A, value: '1000000000000000000', revertOnError: true }] },
  { name: 'call with data plus fee tx', chainId: '13371', nonce: '5', txs: [
    { to: B, data: hex(68, 3), revertOnError: true }, { to: A, value: '123456789', revertOnError: true }] },
  { name: 'long data, flags, gas limit, big nonce', chainId: '13473', nonce: '79228162514264337593543950338', txs: [
    { to: B, data: hex(257, 9), gasLimit: '300000', delegateCall: true }, { to: A, value: '0' }, { to: B, data: '0x', revertOnError: true }] },
  { name: 'empty batch', chainId: '1', nonce: '0', txs: [] },
];
const sig65 = hex(65, 11);
const txsetOut = txsets.map((s) => {
  const n = norm(s.txs); const nonce = BigInt(s.nonce); const chainId = BigInt(s.chainId);
  const digest = digestOf(nonce, n);
  const ownerSig = encodeSeq({ threshold: 1, signers: [{ isDynamic: false, unrecovered: true, weight: 1, signature: `${sig65}02` }] });
  return {
    name: s.name, chainId: s.chainId, wallet: WALLET, nonce: s.nonce,
    txs: s.txs.map((t) => ({ delegateCall: t.delegateCall === true, revertOnError: t.revertOnError === true, gasLimit: String(t.gasLimit ?? 0), to: t.to, value: String(t.value ?? 0), data: t.data ?? '0x' })),
    encodedTxs: encodeAbiParameters(META, [n]),
    digest,
    subDigestHash: keccak256(subDigest(chainId, WALLET, digest)),
    sig65,
    ownerSignature: ownerSig,
    executeCall: encodeFunctionData({ abi: EXECUTE_ABI, functionName: 'execute', args: [n, nonce, ownerSig] }),
  };
});

const relayerPartsets = [
  [{ isDynamic: false, unrecovered: true, weight: 1, signature: hex(66, 50) }],
  [{ weight: 1, address: '0xffffffffffffffffffffffffffffffffffffff01' }, { isDynamic: true, unrecovered: true, weight: 1, address: '0x0000000000000000000000000000000000000abc', signature: hex(90, 60) }],
];
const owners = ['0x7777777777777777777777777777777777777777', '0x0000000000000000000000000000000000000001', '0xffffffffffffffffffffffffffffffffffffffff'];
const packOut = [];
for (const parts of relayerPartsets) {
  const relayerSig = encodeSeq({ threshold: 0, signers: parts }).slice(6); // drop 0x + 2-byte threshold, keep the 0x-less tail
  for (const owner of owners) packOut.push({ sig65, owner, relayer: relayerSig, packed: pack(sig65, owner, relayerSig) });
}

const personal = ['', 'hello', 'Only sign this message from Immutable Passport', 'héllo wörld ✓ 𝄞', 'x'.repeat(300)]
  .map((m) => ({ message: m, hash: hashMessage(m) }));

const D = (name, chainId, extra = {}) => ({ name, version: '1', chainId, verifyingContract: A, ...extra });
const mail = {
  types: {
    Person: [{ name: 'name', type: 'string' }, { name: 'wallets', type: 'address[]' }],
    Mail: [{ name: 'from', type: 'Person' }, { name: 'to', type: 'Person[]' }, { name: 'contents', type: 'string' }],
  },
  domain: D('Ether Mail', 1), primaryType: 'Mail',
  message: {
    from: { name: 'Cow', wallets: ['0xCD2a3d9F938E13CD947Ec05AbC7FE734Df8DD826', '0xDeaDbeefdEAdbeefdEadbEEFdeadbeEFdEaDbeeF'] },
    to: [{ name: 'Bob', wallets: ['0xbBbBBBBbbBBBbbbBbbBbbbbBBbBbbbbBbBbbBBbB'] }],
    contents: 'Hello, Bob!',
  },
};
const typed = [
  mail,
  { types: { T: [{ name: 'a', type: 'uint256' }, { name: 'b', type: 'int256' }, { name: 'c', type: 'int8' }, { name: 'd', type: 'bool' },
                 { name: 'e', type: 'bytes32' }, { name: 'f', type: 'bytes' }, { name: 'g', type: 'bytes4' }, { name: 'h', type: 'uint64[]' },
                 { name: 'i', type: 'string[2]' }, { name: 'j', type: 'uint256[][]' }] },
    domain: { name: 'Types', chainId: 13473 }, primaryType: 'T',
    message: { a: '115792089237316195423570985008687907853269984665640564039457584007913129639935', b: '-57896044618658097711785492504343953926634992332820282019728792003956564819968',
               c: -128, d: true, e: hex(32, 1), f: '0xabc', g: '0xdeadbeef', h: [1, '2', '0x03'], i: ['x', 'yz'], j: [[1, 2], [], [3]] } },
  { types: { Order: [{ name: 'maker', type: 'address' }, { name: 'amount', type: 'uint256' }, { name: 'tag', type: 'bytes' }] },
    domain: { name: 'Orders', version: '2', verifyingContract: B, salt: hex(32, 5) }, primaryType: 'Order',
    message: { maker: A, amount: 42, tag: '0x' } },
  { types: { Nested: [{ name: 'inner', type: 'Inner' }, { name: 'list', type: 'Inner[]' }], Inner: [{ name: 'v', type: 'uint8' }] },
    domain: { chainId: 1 }, primaryType: 'Nested', message: { inner: { v: 255 }, list: [{ v: 1 }, { v: 2 }] } },
].map((p) => ({ payload: p, hash: hashTypedData({ domain: p.domain, types: p.types, primaryType: p.primaryType, message: p.message }) }));

const addrs = [A, B, '0xCD2a3d9F938E13CD947Ec05AbC7FE734Df8DD826', WALLET, '0xde709f2102306220921060314715629080e2fb77']
  .map((a) => ({ lower: a.toLowerCase(), checksum: getAddress(a) }));

const nonces = [['0', '0'], ['1', '7'], ['5', '3'], ['340282366920938463463374607431768211455', '1']].map(([space, n]) => ({
  space, n, encoded: (BigInt(n) + BigInt(space) * (2n ** 96n)).toString(),
}));

console.log(JSON.stringify({ viem: '2.18.x', addrs, nonces, txsets: txsetOut, pack: packOut, personal, typed }, null, 1));
