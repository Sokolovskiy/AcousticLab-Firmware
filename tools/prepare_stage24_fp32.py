"""Reconstruct Extended without training; gate export on all-output TFLite parity.

Run with the existing research TensorFlow environment. Research inputs are read-only.
"""
import csv
import hashlib
import json
import os
from pathlib import Path
import sys

sys.dont_write_bytecode = True
os.environ.setdefault('TF_ENABLE_ONEDNN_OPTS', '0')
os.environ.setdefault('TF_CPP_MIN_LOG_LEVEL', '2')
import numpy as np

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT.parent / 'AcousticLab'
STAGE4 = SOURCE / 'research/esp32s3_stage4_20261215'
EXT = SOURCE / 'research/yamnet_extended/models'
OUT = ROOT / 'out/stage24/fp32'


def sha(path):
    with path.open('rb') as source:
        return hashlib.file_digest(source, 'sha256').hexdigest()


def main():
    import tensorflow as tf
    OUT.mkdir(parents=True, exist_ok=False)
    metadata = json.loads((EXT / 'model_metadata.json').read_text())
    paths = [SOURCE / 'models/yamnet-reference.h5', EXT / 'drone_column.npz',
             EXT / 'yamnet_extended_fp32.tflite', EXT / 'yamnet_extended_class_map.csv',
             STAGE4 / 'prepared/calibration.npy', STAGE4 / 'prepared/evaluation.npy']
    hashes = {str(p.relative_to(SOURCE)): sha(p) for p in paths}
    assert sha(paths[0]) == metadata['original_weights_sha256']
    assert sha(paths[2]) == metadata['exports']['fp32']['sha256']
    assert sha(paths[3]) == metadata['class_map_sha256']
    pinned = {
        paths[1]: '29f27cc2b5f9e99c9ecb220c25b0511fc705ef6bba37cbd01356f748c6d48ab6',
        paths[4]: '481a6da31a5ca1bdbc970499bd09a51d0b25040080514bcc7e555f625db74362',
        paths[5]: '9bbc7e8d7d1d1670c32502b2c45a6fddffd1febfb80eb19313ccbe096af239bf',
    }
    for path, digest in pinned.items():
        if sha(path) != digest:
            raise RuntimeError(f'Frozen source mismatch: {path}')
    classes = list(csv.DictReader(paths[3].open(encoding='utf-8-sig')))
    assert len(classes) == 522 and [int(c['index']) for c in classes] == list(range(522))
    assert classes[521]['display_name'] == 'Drone' and classes[521]['mid'] == 'custom:drone'
    sys.path.insert(0, str(SOURCE))
    from vendor.yamnet import params, yamnet
    p = params.Params()
    original = yamnet.yamnet_frames_model(p)
    original.load_weights(str(paths[0]))
    inp = tf.keras.Input(batch_shape=(1, 96, 64), name='mel')
    scores, _ = yamnet.yamnet(inp, p)
    base = tf.keras.Model(inp, scores)
    base.set_weights(original.get_weights())
    dense = next(layer for layer in base.layers if isinstance(layer, tf.keras.layers.Dense))
    kernel, bias = dense.get_weights()
    column = np.load(paths[1])
    head = tf.keras.layers.Dense(522, activation='sigmoid', name='extended_classifier')
    model = tf.keras.Model(inp, head(dense.input))
    head.set_weights([np.column_stack((kernel, column['kernel'])), np.r_[bias, column['bias']]])
    interpreter = tf.lite.Interpreter(model_path=str(paths[2]), num_threads=1,
        experimental_op_resolver_type=tf.lite.experimental.OpResolverType.BUILTIN_WITHOUT_DEFAULT_DELEGATES)
    interpreter.allocate_tensors()
    inputs = np.concatenate([np.load(paths[4]), np.load(paths[5])])
    expected, predicted = [], []
    for row in inputs:
        interpreter.set_tensor(interpreter.get_input_details()[0]['index'], row)
        interpreter.invoke()
        expected.append(interpreter.get_tensor(interpreter.get_output_details()[0]['index'])[0])
        predicted.append(model(row, training=False).numpy()[0])
    expected, predicted = np.array(expected), np.array(predicted)
    passed = bool(np.allclose(predicted, expected, atol=2e-5, rtol=2e-4))
    report = dict(passed=passed, samples=len(inputs), outputs=522, atol=2e-5, rtol=2e-4,
                  max_absolute_error=float(np.max(np.abs(expected-predicted))),
                  source_sha256=hashes, tensorflow=tf.__version__, numpy=np.__version__)
    (OUT / 'equivalence.json').write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps(report, indent=2))
    if not passed:
        raise RuntimeError('Extended FP32 reconstruction differs from TFLite; PTQ blocked')
    arrays, inventory = {}, []
    for index, layer in enumerate(model.layers):
        values = layer.get_weights()
        if values:
            keys = [f'w{index}_{i}' for i in range(len(values))]
            arrays.update(zip(keys, values))
            inventory.append(dict(name=layer.name, type=type(layer).__name__, keys=keys))
    np.savez(OUT / 'weights.npz', **arrays)
    np.save(OUT / 'tflite-reference.npy', expected)
    (OUT / 'keras-layers.json').write_text(json.dumps(inventory, indent=2) + '\n')


if __name__ == '__main__':
    main()
